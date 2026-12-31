// Draw replacements and revealed-draw notices, split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using serverrules::faceOf;

namespace effectsupport
{
void addRevealedCards(Event_GameLogNotice &notice, Server_CardZone *library, const QList<int> &ids)
{
    for (int id : ids) {
        // The library is a hidden zone, where getCard() takes a position, not an id.
        const Server_Card *card = nullptr;
        if (library) {
            for (const Server_Card *candidate : library->getCards()) {
                if (candidate->getId() == id) {
                    card = candidate;
                    break;
                }
            }
        }
        if (!card) {
            continue;
        }
        ServerInfo_Card *info = notice.add_revealed_cards();
        info->set_id(id);
        info->set_name(card->getName().toStdString());
        const QString providerId = card->getProviderId();
        if (!providerId.isEmpty()) {
            info->set_provider_id(providerId.toStdString());
        }
    }
}

void noteRevealedDraw(GameEventStorage &ges, Server_Player *drawer, const QList<int> &drawnCardIds)
{
    // Nothing moves, so this is a notice only (the same shape as a Reveal of hand cards): the names become public,
    // the cards stay in the hand. Sent to everyone by default.
    Server_CardZone *hand = drawer ? drawer->getZones().value(ZoneNames::HAND) : nullptr;
    if (!hand || drawnCardIds.isEmpty()) {
        return;
    }
    QStringList names;
    for (const Server_Card *card : hand->getCards()) {
        if (drawnCardIds.contains(card->getId())) {
            names.append(card->getName());
        }
    }
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::LIBRARY_LOOKED);
    notice.set_zone_name(ZoneNames::HAND);
    notice.set_value(names.size());
    notice.set_reason(QStringLiteral("%1 drew and revealed: %2")
                          .arg(drawer->getPlayerName(), names.join(QStringLiteral(", ")))
                          .toStdString());
    ges.enqueueGameEvent(notice, drawer->getPlayerId());
}

namespace
{
struct DrawLine
{
    int index = 0;
    int numCards = 2;
    int loseLife = 0;
    bool notFirstInDrawStep = false;
    bool hellbent = false;
    int rankClass = 0;
    QString kind;
    const Server_Card *holder = nullptr;
    bool prevent = false;  ///< t5b: `Prevent$ True`: the draw is skipped
    bool optional = false; ///< t8-339: `Prevent$ True | Optional$ True`: the controller is asked first
    const Server_Player *controller = nullptr; ///< who answers an optional line
    /// `FirstExtraCardDrawnThisTurn$ True`: 0 not such a line (or it does not apply), 1 applies to the first card of
    /// the draw, 2 would apply but the plan cannot tell which card of a multi-card draw is the extra one.
    int firstExtra = 0;
};

enum class DrawOrderFailure
{
    None,
    Choice,
    Unknown,
    TooMany
};

struct SingleStepState
{
    bool settled = false;
    int draws = 0;
    int loseLife = 0;
    int handSize = 0;
    int librarySize = 0;
    int drawnInDrawStep = 0;
    DrawOrderFailure failure = DrawOrderFailure::None;
    const Server_Card *failedCard = nullptr;
};

bool drawPhaseMatches(const QString &activePhases, int activePhase)
{
    static const QHash<QString, int> phaseIds = {
        {QStringLiteral("untap"), 0},
        {QStringLiteral("upkeep"), 1},
        {QStringLiteral("draw"), 2},
        {QStringLiteral("main1"), 3},
        {QStringLiteral("begincombat"), 4},
        {QStringLiteral("declareattackers"), 5},
        {QStringLiteral("declareblockers"), 6},
        {QStringLiteral("combatdamage"), 7},
        {QStringLiteral("endcombat"), 8},
        {QStringLiteral("main2"), 9},
        {QStringLiteral("end"), 10},
    };
    for (const QString &raw : activePhases.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString token = raw.trimmed().toLower();
        if (!phaseIds.contains(token) || phaseIds.value(token) == activePhase) {
            return true;
        }
    }
    return false;
}

bool drawLineIsLibraryEmptyCheck(const rules::ScriptAbility &line)
{
    return line.param(QStringLiteral("PresentZone")).trimmed() == QLatin1String("Library") &&
           line.param(QStringLiteral("PresentCompare")).trimmed() == QLatin1String("EQ0") &&
           line.param(QStringLiteral("IsPresent")).trimmed() == QLatin1String("Card.YouOwn");
}

bool drawLineMayApply(const Server_Game *game,
                      const rules::ScriptAbility &line,
                      const Server_Player *holder,
                      const Server_Player *drawer,
                      int count,
                      bool hasDrawReplacers,
                      const DrawCheckContext &ctx,
                      int drawerHandSize,
                      int drawerLibrarySize,
                      const QList<int> &rememberedPlayers,
                      bool &deferredDrawerEmptyLib)
{
    deferredDrawerEmptyLib = false;
    if (line.api != QLatin1String("Draw") && line.api != QLatin1String("DrawCards")) {
        return false;
    }
    if (line.has(QStringLiteral("ActiveZones"))) {
        const QString zones = line.param(QStringLiteral("ActiveZones")).trimmed();
        if (!zones.contains(QLatin1String("Battlefield")) && !zones.contains(QLatin1String("Command"))) {
            return false;
        }
    }
    if (line.param(QStringLiteral("Number")).trimmed() == QLatin1String("GE2") && count < 2 && !hasDrawReplacers) {
        return false;
    }
    if (line.has(QStringLiteral("ValidCause"))) {
        const QString cause = line.param(QStringLiteral("ValidCause")).trimmed();
        if (cause.contains(QLatin1String("Cycling"), Qt::CaseInsensitive) && !ctx.isCycling) {
            return false;
        }
    }
    if (line.has(QStringLiteral("ActivePhases")) &&
        !drawPhaseMatches(line.param(QStringLiteral("ActivePhases")), game->getActivePhase())) {
        return false;
    }
    if (line.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True") && holder &&
        game->getActivePlayer() != holder->getPlayerId()) {
        return false;
    }
    const QString validPlayer = line.param(QStringLiteral("ValidPlayer")).trimmed();
    const bool holderIsDrawer = holder == drawer;
    if (validPlayer == QLatin1String("Player.IsRemembered") || validPlayer == QLatin1String("RememberedPlayer")) {
        // t8-341: the line replaces the draws of the player the holder remembered (Plagiarize). A printed line has no
        // remembered set, so it never applies; an Effect's line is checked against what it remembered.
        return rememberedPlayers.contains(drawer->getPlayerId());
    }
    if (validPlayer == QLatin1String("You") && !holderIsDrawer) {
        return false;
    }
    if ((validPlayer == QLatin1String("Opponent") || validPlayer == QLatin1String("Player.Opponent")) &&
        holderIsDrawer) {
        return false;
    }
    if (line.param(QStringLiteral("Hellbent")).trimmed() == QLatin1String("True") && holder) {
        const Server_CardZone *hand = holder->getZones().value(ZoneNames::HAND);
        const int handSize = holderIsDrawer ? drawerHandSize : (hand ? int(hand->getCards().size()) : 0);
        if (handSize > 0) {
            return false;
        }
    }
    if (drawLineIsLibraryEmptyCheck(line) && holder) {
        if (holderIsDrawer) {
            if (drawerLibrarySize > 0) {
                deferredDrawerEmptyLib = true;
                return false;
            }
        } else {
            const Server_CardZone *library = holder->getZones().value(ZoneNames::DECK);
            if (library && !library->getCards().isEmpty()) {
                return false;
            }
        }
    }
    return true;
}

SingleStepState solveSingleDraw(const QList<DrawLine> &lines,
                                quint64 allowedMask,
                                int handSize,
                                int librarySize,
                                int drawnInDrawStep,
                                bool inDrawStep,
                                bool drawStepHistoryUncertain,
                                int &budget)
{
    SingleStepState out;
    out.handSize = handSize;
    out.librarySize = librarySize;
    out.drawnInDrawStep = drawnInDrawStep;
    if (budget <= 0) {
        out.failure = DrawOrderFailure::TooMany;
        return out;
    }
    --budget;

    SingleStepState start;
    start.handSize = handSize;
    start.librarySize = librarySize;
    start.drawnInDrawStep = drawnInDrawStep;

    DrawOrderFailure subFailure = DrawOrderFailure::None;
    const Server_Card *subFailedCard = nullptr;

    const auto applies = [&](const SingleStepState &state, const DrawLine &line) {
        if (state.settled || !(allowedMask & (quint64(1) << line.index))) {
            return Applicability::No;
        }
        if (line.notFirstInDrawStep) {
            if (drawStepHistoryUncertain) {
                return Applicability::Unknown;
            }
            if (inDrawStep && state.drawnInDrawStep == 0) {
                return Applicability::No;
            }
        }
        if (line.firstExtra == 2) {
            return Applicability::Unknown;
        }
        // The draw step's own card is still to come: only a later sub-draw of that same draw (another line split it) is
        // the first extra draw of the turn.
        if (line.firstExtra == 3 && state.drawnInDrawStep < 1) {
            return Applicability::No;
        }
        if (line.hellbent && state.handSize > 0) {
            return Applicability::No;
        }
        return Applicability::Yes;
    };

    const auto apply = [&](const SingleStepState &state, const DrawLine &line) {
        SingleStepState next = state;
        next.loseLife = int(std::min<qint64>(100000, qint64(next.loseLife) + line.loseLife));
        quint64 subMask = allowedMask & ~(quint64(1) << line.index);
        for (int j = 0; j < line.numCards; ++j) {
            const SingleStepState sub =
                solveSingleDraw(lines, subMask, next.handSize, next.librarySize, next.drawnInDrawStep, inDrawStep,
                                drawStepHistoryUncertain, budget);
            if (sub.failure != DrawOrderFailure::None) {
                subFailure = sub.failure;
                subFailedCard = sub.failedCard ? sub.failedCard : line.holder;
                next.failure = sub.failure;
                next.failedCard = subFailedCard;
                break;
            }
            next.draws = int(std::min<qint64>(100000, qint64(next.draws) + sub.draws));
            next.loseLife = int(std::min<qint64>(100000, qint64(next.loseLife) + sub.loseLife));
            next.handSize = sub.handSize;
            next.librarySize = sub.librarySize;
            next.drawnInDrawStep = sub.drawnInDrawStep;
            if (sub.draws > 0) {
                // A card is drawn now, so a later sub-draw is no longer the first extra draw of the turn.
                for (const DrawLine &other : lines) {
                    // A pending-own-card line (3) is spent only once a draw beyond the step's own card was made.
                    if (other.firstExtra && (other.firstExtra != 3 || next.drawnInDrawStep >= 2)) {
                        subMask &= ~(quint64(1) << other.index);
                    }
                }
            }
        }
        next.settled = true;
        return next;
    };

    const auto better = [](const SingleStepState &a, const SingleStepState &b) {
        if (a.failure != DrawOrderFailure::None || b.failure != DrawOrderFailure::None) {
            return false;
        }
        return a.draws >= b.draws && a.loseLife <= b.loseLife;
    };

    const auto stateKey = [](const SingleStepState &s) {
        return QStringLiteral("%1:%2:%3:%4:%5:%6:%7")
            .arg(s.settled ? 1 : 0)
            .arg(s.draws)
            .arg(s.loseLife)
            .arg(s.handSize)
            .arg(s.librarySize)
            .arg(s.drawnInDrawStep)
            .arg(int(s.failure));
    };

    const auto lineKind = [](const DrawLine &line) { return line.kind; };

    const OrderResult<SingleStepState> result =
        orderReplacements(start, lines, applies, apply, better, stateKey, lineKind);
    if (subFailure != DrawOrderFailure::None) {
        out.failure = subFailure;
        out.failedCard = subFailedCard;
        return out;
    }
    if (result.kind != OrderResult<SingleStepState>::Kind::Unique) {
        out.failure = result.kind == OrderResult<SingleStepState>::Kind::Choice
                          ? DrawOrderFailure::Choice
                          : (result.kind == OrderResult<SingleStepState>::Kind::TooMany ? DrawOrderFailure::TooMany
                                                                                        : DrawOrderFailure::Unknown);
        out.failedCard = result.unknownLine >= 0 ? lines.value(result.unknownLine).holder
                                                 : (lines.isEmpty() ? nullptr : lines.first().holder);
        return out;
    }
    if (!result.state.settled) {
        out.draws = 1;
        out.loseLife = 0;
        if (out.librarySize > 0) {
            --out.librarySize;
            ++out.handSize;
            ++out.drawnInDrawStep;
        }
        return out;
    }
    return result.state;
}

bool g_drawBodiesTrusted = false;
} // namespace

void setDrawBodiesTrustedForTest(bool trusted)
{
    g_drawBodiesTrusted = trusted;
}

DrawReplacementPlan planDrawReplacement(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Player *drawer,
                                        int count,
                                        const DrawCheckContext &ctx,
                                        DrawBodies bodies)
{
    DrawReplacementPlan out;
    if (count <= 0 || !drawer) {
        return out;
    }
    if (!game || !game->getAutomateCardEffects()) {
        out.draws = count;
        return out;
    }
    const serverrules::BoardEvalScope evalScope(game, library); // read-only: a plan is made, nothing is drawn yet

    const Server_CardZone *deck = drawer->getZones().value(ZoneNames::DECK);
    const Server_CardZone *hand = drawer->getZones().value(ZoneNames::HAND);
    const int initialLibrarySize = qMax(0, (deck ? int(deck->getCards().size()) : 0) + ctx.librarySizeDelta);
    const int initialHandSize = qMax(0, (hand ? int(hand->getCards().size()) : 0) + ctx.handSizeDelta);

    // 1. Usable Dredge N in the drawer's public graveyard refuses the draw (CR 702.52a, 702.52b).
    const Server_CardZone *graveyard = drawer->getZones().value(ZoneNames::GRAVE);
    for (const Server_Card *card : graveyard ? graveyard->getCards() : QList<Server_Card *>()) {
        if (card->getFaceDown()) {
            continue;
        }
        // faceOf also looks for ability loss, which walks the whole board: only a card with Dredge asks for it.
        const rules::CardFace *printed = serverrules::textBoxFaceOf(library, card);
        if (!printed || std::none_of(printed->keywords.cbegin(), printed->keywords.cend(), [](const QString &keyword) {
                return keyword.startsWith(QLatin1String("Dredge:"));
            })) {
            continue;
        }
        const rules::CardFace *face = faceOf(library, card);
        for (const QString &keyword : face ? face->keywords : QStringList()) {
            if (!keyword.startsWith(QLatin1String("Dredge:"))) {
                continue;
            }
            bool ok = false;
            const int n = keyword.mid(7).split(QLatin1Char(' ')).first().toInt(&ok);
            if (!ok || initialLibrarySize >= n) {
                out.refusedBy = card;
                out.gapApi = QStringLiteral("Dredge");
                out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(card->getName());
                return out;
            }
        }
    }

    // 2. Collect supported DrawAmountLines for the drawer and any unsupported DrawEvent candidates.
    struct Candidate
    {
        const Server_Card *card = nullptr;
        const Server_Player *controller = nullptr;
        rules::ScriptAbility line;
        int lineIndex = -1;
        bool bodyOk = false;   ///< C1-4: a permanent's own supported `ReplaceWith$ <DB$>` body (never an Effect's)
        bool optional = false; ///< C1-7: the line says `Optional$ True`
        std::optional<rules::ReplacementSpec::DrawBody> drawBody; ///< C1-9: the body is itself a draw
        std::optional<rules::ReplacementSpec::RunChain> chain;    ///< C1-9: the body line's own conditions
        bool wholeCount = false; ///< C1-9: `Event$ DrawCards`: the body replaces the whole instruction
        /// T6: the line's board gate (Archmage Ascension): 1 holds, 0 does not, -1 cannot be measured here.
        int conditionHolds = 1;
        /// D3: the EffectStatic that holds the line (-1: a permanent's own line); it is retired after the body.
        int effectId = -1;
        QList<const Server_Card *> remembered; ///< D3: what that Effect remembers (the body may read it)
        QList<int> rememberedPlayers;          ///< t8-341: the players it remembered (ValidPlayer$ Player.IsRemembered)
        const rules::CardFace *face = nullptr; ///< the face the line was read from
        bool lineHeld = false; ///< t8-341: the line is granted by a static, not one of @ref face replacements
    };
    QList<DrawLine> lines;
    QList<Candidate> unsupported;
    // C1-1: with a scope active, no DrawEvent line anywhere means neither scan below finds a candidate.
    bool noDrawReplacement = false;
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        serverrules::ensureReplacementIndex(*cache);
        noDrawReplacement = (cache->replacementEventsMask & rules::ReplacementSpec::DrawEvent) == 0;
    }
    const QList<Server_Player *> players =
        noDrawReplacement ? QList<Server_Player *>() : serverrules::livePlayers(game);
    // t5b: a prevent line that only applies once the library is empty, while it is not empty yet: if this draw runs
    // past the library, the plan is left to the player rather than guessed.
    const Server_Card *deferredPrevent = nullptr;
    for (Server_Player *holder : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(holder)) {
            if (permanent->getFaceDown() || permanent->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            const QList<rules::ScriptAbility> faceLines = face ? face->replacements : QList<rules::ScriptAbility>();
            for (int lineIndex = 0; lineIndex < faceLines.size(); ++lineIndex) {
                const rules::ScriptAbility &r = faceLines.at(lineIndex);
                const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
                if (!(spec.events & rules::ReplacementSpec::DrawEvent) || spec.kind == rules::ReplacementSpec::Inert) {
                    continue;
                }
                // CR 614.5: a line already applied to this event gets no second opportunity.
                if (ctx.usedReplacements.contains({permanent, permanent->getZoneChanges(), lineIndex})) {
                    continue;
                }
                if (spec.kind == rules::ReplacementSpec::DrawAmountLine) {
                    const auto &da = spec.drawAmount;
                    // t5b: a prevent line may apply to a draw by another player (`ValidPlayer$ Player`), which the
                    // line filter judges; the amount lines only ever replace the drawer's own draw.
                    bool applies = holder == drawer;
                    if (da.prevent) {
                        bool deferred = false;
                        applies = drawLineMayApply(game, r, holder, drawer, count, !lines.isEmpty(), ctx,
                                                   initialHandSize, initialLibrarySize, {}, deferred);
                        if (deferred) {
                            deferredPrevent = permanent;
                        }
                    }
                    // The first draw of the turn beyond the draw step's own card. A draw already planned this turn
                    // counts (ctx delta). Before or outside the drawer's draw step nothing is spared; in it the first
                    // card is.
                    int firstExtra = 0;
                    if (applies && da.firstExtra) {
                        const auto history = game->getTurnHistory();
                        const int drawn =
                            (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
                        const bool ownTurn = game->getActivePlayer() == drawer->getPlayerId();
                        const int phase = game->getActivePhase();
                        const int spared = ownTurn && phase >= 2 ? 1 : 0; // the draw step's own card, once made
                        const bool inOwnDrawStep = ownTurn && phase == 2;
                        const bool ownCardPending = inOwnDrawStep && drawn == 0; // the step's own card is next
                        // In the draw step the history may not tell which card is the step's own (a nested draw).
                        // After the draw step, one earlier draw may be the step's card or an earlier cantrip (the step
                        // may have drawn nothing: first turn on the play, a skipped draw); the history cannot say.
                        // In the draw step itself one earlier draw may equally be an upkeep draw (the history does not
                        // record the phase), so the step's own card cannot be told apart either.
                        const bool afterStepAmbiguous = ownTurn && phase >= 2 && drawn == 1;
                        const bool uncertain = (inOwnDrawStep && ctx.assumeUnknownDrawStep) || afterStepAmbiguous;
                        const bool extraNow = drawn <= spared && !ownCardPending && !afterStepAmbiguous;
                        // Cards after the first of a multi-card draw (or after the draw step's own card) are extra
                        // draws too: the plan cannot tell which one is replaced, so it is left to the player.
                        const bool laterCardsExtra = count > 1 && (extraNow || ownCardPending);
                        // A single card that is the step's own can still be split by another line into sub-draws, the
                        // later of which is the first extra draw (CR 121.6, 614.5, 616.1): keep the line, judged per
                        // sub-draw (3).
                        const bool splitExtra = ownCardPending && count == 1 && !uncertain;
                        applies = extraNow || uncertain || laterCardsExtra || splitExtra;
                        firstExtra = !applies ? 0 : (uncertain || laterCardsExtra ? 2 : (splitExtra ? 3 : 1));
                    }
                    if (applies) {
                        lines.append({int(lines.size()), da.numCards, da.loseLife, da.notFirstInDrawStep, da.hellbent,
                                      0,
                                      QStringLiteral("%1:%2:%3:%4:%5")
                                          .arg(da.numCards)
                                          .arg(da.loseLife)
                                          .arg(da.notFirstInDrawStep ? 1 : 0)
                                          .arg(da.hellbent ? 1 : 0)
                                          .arg(da.firstExtra ? 1 : 0),
                                      permanent, da.prevent, da.optional, holder, firstExtra});
                    }
                } else {
                    int conditionHolds = 1;
                    if (spec.runChain && spec.runChain->condition.conditional) {
                        // T6: the line's board gate ("as long as CARDNAME has six or more quest counters") is measured
                        // against the holder's board before the line applies. An unmeasurable gate refuses the draw.
                        const QList<Server_Player *> live = serverrules::livePlayers(game);
                        rules::BoardView board = serverrules::buildBoard(
                            live, library, holder, permanent, serverrules::anyTypeChangingStatic(live, library));
                        board.yourTurn = game->getActivePlayer() == holder->getPlayerId();
                        const rules::Match m =
                            spec.runChain->condition.evaluate(spec.runChain->condition.measure(board, face->svars));
                        conditionHolds = m == rules::Match::Yes ? 1 : (m == rules::Match::No ? 0 : -1);
                    }
                    const bool bodyOk = bodies == DrawBodies::Allow && spec.runChain &&
                                        (g_drawBodiesTrusted || spec.bodySupported(*face));
                    Candidate cand{permanent, holder, r, lineIndex, bodyOk, bodyOk && spec.runChain->optional};
                    cand.face = face;
                    cand.conditionHolds = conditionHolds;
                    if (bodyOk) {
                        cand.chain = spec.runChain;
                        cand.wholeCount = r.api == QLatin1String("DrawCards");
                        if (spec.runChain->body.api == QLatin1String("Draw")) {
                            cand.drawBody = rules::ReplacementSpec::parseDrawBody(*face, spec.runChain->body);
                            // t5b: a Draw link with more to it (a SubAbility, another Defined) runs link by link.
                            cand.bodyOk = cand.drawBody.has_value() || bodyOk;
                        }
                    }
                    unsupported.append(cand);
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source :
         noDrawReplacement ? QList<serverrules::EffectReplacementSource>()
                           : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*source.face, r);
            if (!(spec.events & rules::ReplacementSpec::DrawEvent) || spec.kind == rules::ReplacementSpec::Inert) {
                continue;
            }
            // CR 614.5: the same Effect line gets no second opportunity inside a draw its own body makes.
            if (ctx.usedReplacements.contains({source.card, source.card->getZoneChanges(), -1})) {
                continue;
            }
            Candidate cand{source.card, source.controller, r};
            cand.effectId = source.effectId;
            cand.remembered = source.remembered;
            cand.rememberedPlayers = source.rememberedPlayers;
            cand.face = source.face;
            cand.lineHeld = source.effectId < 0;
            if (spec.runChain) {
                cand.chain = spec.runChain;
                cand.bodyOk = bodies == DrawBodies::Allow && (g_drawBodiesTrusted || spec.bodySupported(*source.face));
                cand.optional = cand.bodyOk && spec.runChain->optional;
                if (spec.runChain->condition.conditional) {
                    // T6: an Effect line's board gate is not measured here; refuse rather than ignore it.
                    cand.conditionHolds = -1;
                }
            }
            unsupported.append(cand);
        }
    }

    QList<Candidate> deferredEmptyLibrary;
    QList<Candidate> bodyLines; // C1-4: body lines that apply to every draw
    for (const Candidate &c : unsupported) {
        if (c.chain && c.chain->condition.conditional) {
            if (c.conditionHolds == 0) {
                continue; // T6: the line's board gate does not hold, so it does not apply to this draw
            }
            if (c.conditionHolds < 0) {
                out.refusedBy = c.card;
                out.gapApi = c.line.api;
                out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
                return out;
            }
        }
        bool deferred = false;
        if (drawLineMayApply(game, c.line, c.controller, drawer, count, !lines.isEmpty(), ctx, initialHandSize,
                             initialLibrarySize, c.rememberedPlayers, deferred)) {
            if (c.bodyOk) {
                // C1-9: `Number$ GE2` is a minimum on the whole instruction's original count.
                if (c.chain && c.chain->number == QLatin1String("GE2") && count < 2) {
                    continue;
                }
                // C1-9: "one or fewer cards in hand" is read for the line's controller as the draw happens.
                if (c.chain && c.chain->handMax >= 0) {
                    const Server_CardZone *holderHand = c.controller->getZones().value(ZoneNames::HAND);
                    const bool holderIsDrawer = c.controller == drawer;
                    if (holderIsDrawer && ctx.assumeUnknownHand) {
                        out.refusedBy = c.card;
                        out.gapApi = c.line.api;
                        out.refusalReason =
                            QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
                        return out;
                    }
                    const int heldCards =
                        holderIsDrawer ? initialHandSize : (holderHand ? int(holderHand->getCards().size()) : 0);
                    if (heldCards > c.chain->handMax) {
                        continue; // the condition fails: the line does not apply to this draw
                    }
                }
                bodyLines.append(c);
                continue;
            }
            out.refusedBy = c.card;
            out.gapApi = c.line.api;
            out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
            return out;
        }
        if (deferred) {
            deferredEmptyLibrary.append(c);
        }
    }

    // C1-4: a second body line, or a body beside a DrawAmountLine, leaves the order to the drawing player.
    const auto refuseBody = [&](const Candidate &c) {
        out.refusedBy = c.card;
        out.gapApi = c.line.api;
        out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
    };
    // D3: one body outcome. An Effect-held line carries its Effect (retired after the body) and what it remembers.
    const auto bodyOutcome = [](const Candidate &c, int replaced) {
        DrawOutcome outcome;
        outcome.body = c.card;
        outcome.bodyController = c.controller;
        const bool held = c.effectId >= 0 || c.lineHeld;
        outcome.lineIndex = held ? -1 : c.lineIndex;
        outcome.optional = c.optional;
        outcome.replacedDraws = replaced;
        outcome.effectId = c.effectId;
        if (held) {
            outcome.line = c.line;
            outcome.lineFace = c.face;
            outcome.remembered = c.remembered;
            outcome.rememberedPlayers = c.rememberedPlayers;
        }
        return outcome;
    };
    if (bodyLines.size() > 1 || (!bodyLines.isEmpty() && (!lines.isEmpty() || !deferredEmptyLibrary.isEmpty()))) {
        refuseBody(bodyLines.first());
        return out;
    }
    if (!bodyLines.isEmpty()) {
        const Candidate &c = bodyLines.first();
        // C1-9: the first card a player draws in their own draw step is not replaced. When earlier draws may already
        // have been the first one, which card that is cannot be told: refuse (the same history DrawAmountLine reads).
        bool skipFirst = false;
        if (c.chain && c.chain->notFirstInDrawStep && game->getActivePlayer() == drawer->getPlayerId() &&
            game->getActivePhase() == 2) {
            const auto history = game->getTurnHistory();
            const int drawnBefore =
                (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
            if (drawnBefore > 0 || ctx.assumeUnknownDrawStep || c.wholeCount) {
                refuseBody(c);
                return out;
            }
            skipFirst = true;
        }
        if (!c.drawBody) {
            // `Event$ DrawCards` replaces the whole instruction: one body run that stands for all @c count cards.
            const int step = c.wholeCount ? std::max(1, count) : 1;
            // D3: a once-only Effect body applies to the next draw only. It is used up by the first card, so the rest
            // of a multi-card draw is drawn normally (CR 121.6: each card is a separate draw).
            const bool onceOnly = c.chain && c.chain->retiresEffect;
            // CR 121.2: each draw from an empty library is replaced on its own, so a body that changes the board
            // (returns a creature, may lose the game) cannot be planned once per card against the same graveyard.
            if (drawLineIsLibraryEmptyCheck(c.line) && !c.wholeCount && count > 1 &&
                !(c.chain && c.chain->body.api == QLatin1String("WinsGame"))) {
                refuseBody(c);
                return out;
            }
            int drawnNormally = 0;
            for (int i = 0; i < count; i += step) {
                if (skipFirst && i == 0) {
                    out.outcomes.append({1, nullptr, nullptr, -1});
                    drawnNormally += 1;
                    continue;
                }
                if (onceOnly && i > 0) {
                    out.outcomes.append({step, nullptr, nullptr, -1});
                    drawnNormally += step;
                    continue;
                }
                out.outcomes.append(bodyOutcome(c, step));
            }
            out.draws = drawnNormally;
            return out;
        }
        // C1-9: a body that draws is planned again for each new drawer with this line used up (CR 614.5), so the
        // permanents that replace each other's draws finish; a draw that another body changes stays manual.
        constexpr int kMaxBodyDepth = 4;
        if (ctx.bodyDepth >= kMaxBodyDepth) {
            refuseBody(c);
            return out;
        }
        QHash<const Server_Player *, int> extraDrawn;
        int totalDrawn = 0;
        const auto drawFor = [&](const Server_Player *who, int amount) {
            DrawCheckContext nested;
            nested.isCycling = ctx.isCycling;
            nested.bodyDepth = ctx.bodyDepth + 1;
            nested.usedReplacements = ctx.usedReplacements;
            nested.usedReplacements.insert({c.card, c.card->getZoneChanges(), c.lineIndex});
            const bool same = who == drawer;
            const auto plannedFor = [&](const Server_Player *player) {
                PlannedDraws planned =
                    player == drawer ? PlannedDraws{ctx.handSizeDelta, ctx.librarySizeDelta, ctx.drawnThisTurnDelta}
                                     : ctx.others.value(player);
                const int extra = extraDrawn.value(player);
                planned.hand += extra;
                planned.library -= extra;
                planned.drawnThisTurn += extra;
                return planned;
            };
            const PlannedDraws own = plannedFor(who);
            nested.handSizeDelta = own.hand;
            nested.librarySizeDelta = own.library;
            nested.drawnThisTurnDelta = own.drawnThisTurn;
            for (const Server_Player *player : players) {
                if (player != who) {
                    nested.others.insert(player, plannedFor(player));
                }
            }
            nested.assumeUnknownDrawStep = ctx.assumeUnknownDrawStep || !same;
            nested.assumeUnknownHand = ctx.assumeUnknownHand || !same;
            const DrawReplacementPlan sub = planDrawReplacement(game, library, who, amount, nested, bodies);
            const auto fail = [&](const Server_Card *by, const QString &why) {
                out = DrawReplacementPlan();
                out.refusedBy = by ? by : c.card;
                out.gapApi = c.line.api;
                out.refusalReason = why;
                return false;
            };
            if (sub.refusedBy) {
                return fail(sub.refusedBy, sub.refusalReason);
            }
            if (sub.loseLife > 0) {
                return fail(c.card, QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName()));
            }
            const auto add = [&](int draws, const Server_Player *owner) {
                out.outcomes.append({draws, nullptr, nullptr, -1, false, owner == drawer ? nullptr : owner});
                totalDrawn += draws;
                extraDrawn[owner] += draws;
            };
            if (sub.outcomes.isEmpty()) {
                add(sub.draws, who);
                return true;
            }
            for (const DrawOutcome &o : sub.outcomes) {
                if (o.body) {
                    return fail(o.body, QStringLiteral("%1 may change this draw; draw by hand").arg(o.body->getName()));
                }
                add(o.draws, o.drawer ? o.drawer : who); // a nested body may have handed the draw on again
            }
            return true;
        };
        const int replaced = c.wholeCount ? count : 1;
        for (int i = 0; i < count; i += replaced) {
            if (skipFirst && i == 0) {
                out.outcomes.append({1, nullptr, nullptr, -1});
                ++totalDrawn;
                extraDrawn[drawer] += 1;
                continue;
            }
            const int amount = c.drawBody->plusReplaced ? replaced + c.drawBody->numCards : c.drawBody->numCards;
            for (const bool replacedPlayer : c.drawBody->order) {
                if (!drawFor(replacedPlayer ? drawer : c.controller, amount)) {
                    return out;
                }
            }
        }
        out.draws = totalDrawn;
        return out;
    }

    int totalDraws = count;
    int totalLoseLife = 0;
    if (!lines.isEmpty()) {
        if (lines.size() > 60) {
            out.refusedBy = lines.first().holder;
            out.gapApi = QStringLiteral("Draw");
            out.refusalReason = QStringLiteral("%1 and too many other draw replacements apply; draw by hand")
                                    .arg(lines.first().holder->getName());
            return out;
        }
        // t5b: a `Prevent$ True` line skips the draw. Alone, it simply draws nothing; beside another replacement
        // the order would be the player's to choose, so that stays manual.
        const bool anyPrevent =
            std::any_of(lines.cbegin(), lines.cend(), [](const DrawLine &line) { return line.prevent; });
        if (anyPrevent) {
            if (lines.size() != 1) {
                out.refusedBy = lines.first().holder;
                out.gapApi = QStringLiteral("Draw");
                out.refusalReason = QStringLiteral("%1 and another draw replacement apply; choose their order and "
                                                   "draw by hand")
                                        .arg(lines.first().holder->getName());
                return out;
            }
            const DrawLine &preventor = lines.first();
            if (preventor.optional) {
                // t8-339: "you may skip that draw" (Obstinate Familiar): one question per card, asked by the
                // resolver; "no" draws the card normally.
                for (int i = 0; i < count; ++i) {
                    DrawOutcome outcome;
                    outcome.body = preventor.holder;
                    outcome.bodyController = preventor.controller;
                    outcome.optional = true;
                    outcome.skipInstead = true;
                    outcome.replacedDraws = 1;
                    out.outcomes.append(outcome);
                }
            }
            out.draws = 0;
            return out;
        }
        const bool inDrawStep = game->getActivePlayer() == drawer->getPlayerId() && game->getActivePhase() == 2;
        const auto history = game->getTurnHistory();
        const int initialTurnDrawn =
            (history ? history->drawn.value(drawer->getPlayerId(), 0) : 0) + ctx.drawnThisTurnDelta;
        const bool drawStepHistoryUncertain = inDrawStep && (initialTurnDrawn > 0 || ctx.assumeUnknownDrawStep);
        bool hasHellbent = false;
        bool hasNotFirst = false;
        for (const DrawLine &line : lines) {
            hasHellbent = hasHellbent || line.hellbent;
            hasNotFirst = hasNotFirst || line.notFirstInDrawStep;
        }

        const quint64 allMask = (quint64(1) << lines.size()) - 1;
        int handSize = initialHandSize;
        int librarySize = initialLibrarySize;
        int drawnInDrawStep = drawStepHistoryUncertain ? 1 : 0;
        int budget = 4096;
        totalDraws = 0;

        for (int i = 0; i < count; ++i) {
            const bool handSettled = handSize > 0 || !hasHellbent || librarySize == 0;
            const bool drawStepSettled =
                !inDrawStep || !hasNotFirst || (!drawStepHistoryUncertain && drawnInDrawStep >= 1) || librarySize == 0;
            const SingleStepState step = solveSingleDraw(lines, allMask, handSize, librarySize, drawnInDrawStep,
                                                         inDrawStep, drawStepHistoryUncertain, budget);
            if (step.failure != DrawOrderFailure::None) {
                const Server_Card *card = step.failedCard ? step.failedCard : lines.first().holder;
                out.refusedBy = card;
                out.gapApi = QStringLiteral("Draw");
                out.refusalReason =
                    step.failure == DrawOrderFailure::Choice
                        ? QStringLiteral("%1 and another draw replacement apply; choose their order and draw by hand")
                              .arg(card->getName())
                        : QStringLiteral("%1 may change this draw; draw by hand").arg(card->getName());
                return out;
            }
            if (handSettled && drawStepSettled) {
                const int remaining = count - i;
                totalDraws = int(std::min<qint64>(100000, qint64(totalDraws) + qint64(remaining) * step.draws));
                totalLoseLife =
                    int(std::min<qint64>(100000, qint64(totalLoseLife) + qint64(remaining) * step.loseLife));
                break;
            }
            totalDraws = int(std::min<qint64>(100000, qint64(totalDraws) + step.draws));
            totalLoseLife = int(std::min<qint64>(100000, qint64(totalLoseLife) + step.loseLife));
            handSize = step.handSize;
            librarySize = step.librarySize;
            drawnInDrawStep = step.drawnInDrawStep;
        }
    }

    // 3. Empty-library draw replacements (Laboratory Maniac) apply if the library runs out before the last draw.
    if (deferredPrevent && totalDraws > initialLibrarySize) {
        // #2054, CR 616.1: beside another empty-library line or an amount line, the order is the drawing player's
        // choice (and an amount line's life loss would be lost here), so that stays manual.
        if (!deferredEmptyLibrary.isEmpty() || !lines.isEmpty()) {
            out.refusedBy = deferredPrevent;
            out.gapApi = QStringLiteral("Draw");
            out.refusalReason = QStringLiteral("%1 and another draw replacement apply; choose their order and draw by "
                                               "hand")
                                    .arg(deferredPrevent->getName());
            return out;
        }
        // t5b: the skip applies once the library runs out, so the draw takes what is left and the rest is skipped.
        out.draws = initialLibrarySize;
        return out;
    }
    if (!deferredEmptyLibrary.isEmpty() && totalDraws > initialLibrarySize) {
        const Candidate &c = deferredEmptyLibrary.first();
        // C1-4: one body line draws what the library holds, then runs once. Life lost may belong to a replaced draw.
        // CR 121.2: every draw past the end of the library is replaced on its own. Only a body that ends the game
        // (WinsGame) is right to run once; any other body re-plans per draw against a changed board, so with more
        // than one replaced draw it stays manual.
        const bool runsOnce =
            totalDraws - initialLibrarySize <= 1 || (c.chain && c.chain->body.api == QLatin1String("WinsGame"));
        if (deferredEmptyLibrary.size() == 1 && c.bodyOk && !c.drawBody && totalLoseLife == 0 && runsOnce) {
            if (initialLibrarySize > 0) {
                out.outcomes.append({initialLibrarySize, nullptr, nullptr, -1});
            }
            out.outcomes.append(bodyOutcome(c, 1));
            out.draws = initialLibrarySize;
            return out;
        }
        out.refusedBy = c.card;
        out.gapApi = c.line.api;
        out.refusalReason = QStringLiteral("%1 may change this draw; draw by hand").arg(c.card->getName());
        return out;
    }

    // 4. Blood Scrivener life loss cannot automate if an unsupported life-loss replacement is present.
    if (totalLoseLife > 0) {
        if (const Server_Card *lifeReplacer = blockingReplacer(library, players, rules::ReplacementSpec::LifeLossEvent,
                                                               nullptr, {}, {}, false, false, nullptr, {drawer, {}})) {
            out.refusedBy = lifeReplacer;
            out.gapApi = QStringLiteral("LoseLife");
            out.refusalReason =
                QStringLiteral("%1 changes how life is lost from this draw; draw by hand").arg(lifeReplacer->getName());
            return out;
        }
    }

    out.draws = totalDraws;
    out.loseLife = totalLoseLife;
    return out;
}
} // namespace effectsupport
