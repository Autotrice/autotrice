// S4-3: EnterPlan & EnterBatch CR 616.1a-g evaluation and replacement execution (see server_enter_event.h).

#include "server_enter_event.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "effects/replacement_order.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_enter_copy.h"
#include "server_etb_counters.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prepared.h"
#include "server_rules_support.h"

#include <QHash>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

void recordUntappedGap(Server_Game *game, const Server_Card *card, EnterPlan &plan)
{
    if (plan.untappedGapRecorded) {
        return;
    }
    plan.untappedGapRecorded = true;
    gaplog::recordGap(game, QStringLiteral("refused:enters-untapped"), card->getName(), {}, QStringLiteral("Moved"),
                      QStringLiteral("EntersUntapped"), QStringLiteral("enter"));
}

bool entersTappedByLine(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &live,
                        const Server_Card *card,
                        const Server_Player *controller,
                        const QSet<const Server_Card *> &entering,
                        const std::function<rules::CardFacts(const Server_Player *, const Server_Card *)> &factsFn = {})
{
    for (Server_Player *holderPlayer : live) {
        Server_CardZone *holderTable = holderPlayer->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : holderTable ? holderTable->getCards() : QList<Server_Card *>()) {
            if (holder == card || entering.contains(holder)) {
                continue;
            }
            const rules::CardFace *holderFace =
                holder->getFaceDown() || holder->isOfferedTrigger() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r :
                 holderFace ? holderFace->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind != rules::ReplacementSpec::EntersTappedLine) {
                    continue;
                }
                // The line's `OppCtrl` / `YouCtrl` is its holder's controller, not the entering card's.
                const rules::CardFacts facts =
                    factsFn ? factsFn(holderPlayer, holder)
                            : serverrules::factsOf(library, card, controller == holderPlayer, card == holder);
                if (spec.entersTappedValid.matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool entersUntappedByLine(
    const rules::CardScriptLibrary &library,
    const QList<Server_Player *> &live,
    const Server_Card *card,
    const Server_Player *controller,
    const QSet<const Server_Card *> &entering,
    bool &unreadable,
    const std::function<rules::CardFacts(const Server_Player *, const Server_Card *)> &factsFn = {})
{
    bool found = false;
    for (Server_Player *holderPlayer : live) {
        Server_CardZone *holderTable = holderPlayer->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : holderTable ? holderTable->getCards() : QList<Server_Card *>()) {
            if (holder == card || entering.contains(holder)) {
                continue;
            }
            const rules::CardFace *holderFace =
                holder->getFaceDown() || holder->isOfferedTrigger() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r :
                 holderFace ? holderFace->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind != rules::ReplacementSpec::EntersUntappedLine) {
                    if (spec.kind == rules::ReplacementSpec::Unsupported &&
                        rules::ReplacementSpec::isEntersUntappedShape(*holderFace, r)) {
                        unreadable = true;
                    }
                    continue;
                }
                const rules::CardFacts facts =
                    factsFn ? factsFn(holderPlayer, holder)
                            : serverrules::factsOf(library, card, controller == holderPlayer, card == holder);
                const rules::Match m = spec.entersTappedValid.matches(facts);
                if (m == rules::Match::Yes) {
                    found = true;
                } else if (m == rules::Match::Unknown) {
                    unreadable = true;
                }
            }
        }
    }
    return found;
}

void refreshTokenMove(rules::TurnHistory &history, const rules::CardScriptLibrary &library, const Server_Card *token)
{
    const QPair<quintptr, int> identity{reinterpret_cast<quintptr>(token), token->getZoneChanges()};
    for (int i = history.moves.size() - 1; i >= 0; --i) {
        if (history.moves[i].token == identity) {
            rules::CardFacts facts = serverrules::factsOf(library, token, true);
            facts.tokenKnown = true;
            facts.isToken = true;
            history.moves[i].facts = facts;
            return;
        }
    }
}

bool selfEnterConditionHolds(const rules::ReplacementSpec::EnterTapped &et,
                             const rules::CardScriptLibrary &library,
                             const QList<Server_Player *> &live,
                             const Server_Player *controller,
                             const Server_Card *card,
                             const QSet<const Server_Card *> &enteringSet,
                             const QHash<int, int> &lifeSpentByPlayer = {})
{
    switch (et.mode) {
        case rules::ReplacementSpec::EnterTapped::Unconditional:
            return true;
        case rules::ReplacementSpec::EnterTapped::ConditionPresent: {
            int count = 0;
            bool unsure = false;
            for (Server_Player *otherPlayer : live) {
                Server_CardZone *otherTable = otherPlayer->getZones().value(ZoneNames::TABLE);
                for (Server_Card *other : otherTable ? otherTable->getCards() : QList<Server_Card *>()) {
                    if (enteringSet.contains(other) || other->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFacts facts =
                        serverrules::factsOf(library, other, otherPlayer == controller, other == card);
                    const rules::Match m = et.selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        unsure = true;
                        break;
                    }
                    if (m == rules::Match::Yes) {
                        ++count;
                    }
                }
                if (unsure) {
                    break;
                }
            }
            return !unsure && et.compare.test(count, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionOpponents: {
            int opponents = 0;
            for (Server_Player *p : live) {
                if (p != controller) {
                    ++opponents;
                }
            }
            return et.compare.test(opponents, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionLowestLife: {
            bool allHaveLife = !live.isEmpty();
            int lowest = 0;
            bool first = true;
            for (Server_Player *p : live) {
                if (!p->hasLifeCounter()) {
                    allHaveLife = false;
                    break;
                }
                const int life = p->getLifeTotal() - lifeSpentByPlayer.value(p->getPlayerId());
                lowest = first ? life : qMin(lowest, life);
                first = false;
            }
            return allHaveLife && et.compare.test(lowest, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::UnlessPayLife:
        case rules::ReplacementSpec::EnterTapped::UnlessReveal:
            return false;
    }
    return false;
}

struct TapOrderState
{
    bool tapped = false;
    int lifePaid = 0;
    bool revealed = false;
};

struct TapOrderLine
{
    enum class Kind
    {
        SelfTapped,
        SelfUnlessLife,
        SelfUnlessReveal,
        ExtTapped,
        ExtUntapped,
        ExtUntappedUnreadable,
    };
    int rankClass = 0; ///< CR 616.1a: self-replacements (0) apply before external ones (1)
    Kind kind = Kind::SelfTapped;
    QString key;
    int lifeCost = 0;
    bool payOrReveal = false;
};

bool betterTapState(const TapOrderState &a, const TapOrderState &b)
{
    const bool untapOk = !a.tapped || b.tapped;
    const bool lifeOk = a.lifePaid <= b.lifePaid;
    const bool revealOk = !a.revealed || b.revealed;
    return untapOk && lifeOk && revealOk;
}

effectsupport::OrderResult<TapOrderState> runTapOrder(const TapOrderState &start, const QList<TapOrderLine> &lines)
{
    return effectsupport::orderReplacements(
        start, lines,
        [](const TapOrderState &, const TapOrderLine &line) {
            return line.kind == TapOrderLine::Kind::ExtUntappedUnreadable ? effectsupport::Applicability::Unknown
                                                                          : effectsupport::Applicability::Yes;
        },
        [](TapOrderState state, const TapOrderLine &line) {
            switch (line.kind) {
                case TapOrderLine::Kind::SelfTapped:
                case TapOrderLine::Kind::ExtTapped:
                    state.tapped = true;
                    break;
                case TapOrderLine::Kind::ExtUntapped:
                    state.tapped = false;
                    break;
                case TapOrderLine::Kind::SelfUnlessLife:
                    if (line.payOrReveal) {
                        state.lifePaid += line.lifeCost;
                    } else {
                        state.tapped = true;
                    }
                    break;
                case TapOrderLine::Kind::SelfUnlessReveal:
                    if (line.payOrReveal) {
                        state.revealed = true;
                    } else {
                        state.tapped = true;
                    }
                    break;
                case TapOrderLine::Kind::ExtUntappedUnreadable:
                    break;
            }
            return state;
        },
        betterTapState,
        [](const TapOrderState &s) {
            return QStringLiteral("%1:%2:%3").arg(s.tapped ? 1 : 0).arg(s.lifePaid).arg(s.revealed ? 1 : 0);
        },
        [](const TapOrderLine &line) { return line.key; });
}

void addCounterDelta(GameEventStorage &ges,
                     Server_Player *controller,
                     Server_CardZone *table,
                     Server_Card *card,
                     const QString &counterType,
                     int delta,
                     QList<ResolveUndoStep> *undoSteps = nullptr)
{
    if (delta <= 0) {
        return;
    }
    const int before = card->getCounter(card->counterIdForType(counterType));
    if (undoSteps) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = controller->getPlayerId();
        if (mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType, before + delta,
                                           &step)) {
            undoSteps->append(step);
        }
    } else {
        mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType, before + delta);
    }
}

QString preMoveCardKey(const Server_Card *card)
{
    const int playerId =
        card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId() : -1;
    return QStringLiteral("p%1c%2").arg(playerId).arg(card ? card->getId() : -1);
}

const rules::CardFace *
projectedFaceOf(const rules::CardScriptLibrary &library, const PreMoveEnterItem &item, const EnterPlan &plan)
{
    if (plan.faceDown) {
        return nullptr;
    }
    if (!plan.chosenCopyName.isEmpty()) {
        const auto lookup = library.find(plan.chosenCopyName);
        return lookup ? &lookup.script->faces[lookup.face] : nullptr;
    }
    if (!plan.tokenScript.isEmpty()) {
        const auto token = library.findToken(plan.tokenScript);
        return token ? &token->faces[0] : nullptr;
    }
    if (!item.card) {
        return nullptr;
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, item.card, plan.initialFace);
    return choice ? &choice.script->faces[choice.face] : nullptr;
}

const rules::CardFace *findStoredCopySourceFace(const rules::CardScriptLibrary &library, const EnterPlan &plan)
{
    if (!plan.copySourceCard.isEmpty()) {
        if (plan.token && !plan.tokenScript.isEmpty() && plan.copyCount <= 1) {
            if (const auto tok = library.findToken(plan.tokenScript)) {
                return &tok->faces[0];
            }
        }
        if (const auto lookup = library.find(plan.copySourceCard)) {
            for (const rules::CardFace &f : lookup.script->faces) {
                if (f.name == plan.copySourceFace) {
                    return &f;
                }
            }
            return &lookup.script->faces[lookup.face];
        }
    }
    if (!plan.copySourceFace.isEmpty()) {
        if (const auto lookup = library.find(plan.copySourceFace)) {
            return &lookup.script->faces[lookup.face];
        }
    }
    return nullptr;
}

QList<std::pair<QString, QString>> revealCandidates(const rules::CardScriptLibrary &library,
                                                    Server_Player *controller,
                                                    const rules::ValidSelector &selector)
{
    QList<std::pair<QString, QString>> choices;
    Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
    for (Server_Card *handCard : hand ? hand->getCards() : QList<Server_Card *>()) {
        const rules::CardFacts facts = serverrules::factsOf(library, handCard, true);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            choices.append({QStringLiteral("reveal:%1").arg(handCard->getId()),
                            QStringLiteral("Reveal %1").arg(handCard->getName())});
        }
    }
    return choices;
}

rules::CardFacts projectedFactsOf(const rules::CardScriptLibrary &library,
                                  const PreMoveEnterItem &item,
                                  const EnterPlan &plan,
                                  const rules::CardFace *face,
                                  bool youControl,
                                  bool isSource,
                                  const Server_Card *holder = nullptr)
{
    rules::CardFacts facts;
    if (holder) {
        facts.sourceChosenKnown = true;
        facts.sourceChosenType = holder->getChosenType();
        facts.sourceChosenColor = holder->getChosenColor();
    }
    facts.youControl = youControl;
    facts.isSource = isSource;
    facts.tapped = plan.tapDecided ? plan.finalTapped : plan.effectTapped;
    facts.tokenKnown = true;
    facts.isToken = plan.token;
    facts.offBattlefield = false;
    facts.countersKnown = true;
    for (auto it = plan.effectCounters.cbegin(); it != plan.effectCounters.cend(); ++it) {
        if (it.value() > 0) {
            const QString forge = it.key() == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                  : it.key() == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                       : it.key().toUpper();
            facts.counters[forge] += it.value();
        }
    }
    if (plan.faceDown) {
        facts.nameless = true;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        facts.cmcKnown = true;
        facts.manaCostKnown = true;
        facts.colorsKnown = true;
        facts.powerKnown = true;
        facts.power = 2;
        facts.toughness = 2;
        return facts;
    }
    if (face) {
        facts.typesKnown = true;
        facts.types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (!plan.copySourceFace.isEmpty()) {
            if (const rules::CardFace *copySrc = findStoredCopySourceFace(library, plan)) {
                const rules::EtbCopySpec copySpec = rules::EtbCopySpec::parse(*copySrc);
                for (const QString &t : copySpec.clone.addTypes) {
                    if (!facts.types.contains(t)) {
                        facts.types.append(t);
                    }
                }
            }
        }
        facts.colorsKnown = rules::faceColors(face->colors, face->manaCost, facts.colors);
        if (rules::keywordsHaveDevoid(face->keywords)) {
            facts.colorsKnown = true;
            facts.colors.clear();
        }
        facts.cmcKnown = true;
        facts.cmc = rules::ManaCost::parse(face->manaCost).manaValue();
        facts.manaCostKnown = true;
        facts.manaCost = face->manaCost;
        facts.keywordsKnown = true;
        facts.keywords = face->keywords;
        int p = 0;
        int t = 0;
        if (face->basePowerToughness(p, t)) {
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
        const bool creature = facts.types.contains(QLatin1String("Creature")) ||
                              facts.types.contains(QLatin1String("Kindred")) ||
                              facts.types.contains(QLatin1String("Tribal"));
        for (const QString &keyword : face->keywords) {
            facts.changeling = facts.changeling || (creature && keyword.trimmed() == QLatin1String("Changeling"));
        }
        if (plan.chosenCopyName.isEmpty() && item.card && !item.card->getName().isEmpty()) {
            facts.nameKnown = true;
            facts.name = item.card->getName();
        }
    } else if (plan.token) {
        facts.cmcKnown = true;
        facts.manaCostKnown = true;
    }
    if (item.card) {
        facts.kickedKnown = item.card->getTimesKicked() >= 0;
        facts.kicked = item.card->getTimesKicked() > 0;
        facts.evokedKnown = true;
        facts.evoked = item.card->isEvoked();
        facts.castFromKnown = !item.card->getCastFromZone().isEmpty();
        facts.castFromZone = item.card->getCastFromZone();
        facts.commanderKnown = true;
        facts.isCommander = item.card->isCommander();
    }
    return facts;
}

QList<Server_Card *> preMoveCopyCandidates(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const rules::EtbCopySpec &spec,
                                           Server_Player *controller,
                                           const Server_Card *entering,
                                           const QSet<const Server_Card *> &excludedFromBoard,
                                           bool &blocked)
{
    QList<Server_Card *> candidates;
    blocked = false;
    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const Server_CardZone *zone = player->getZones().value(grave ? ZoneNames::GRAVE : ZoneNames::TABLE);
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (grave ? (card == entering) : excludedFromBoard.contains(card)) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(library, card, player == controller, false);
            if (grave) {
                facts.ownerKnown = true;
                facts.youOwn = player == controller;
                facts.offBattlefield = true;
            }
            if (spec.clone.choicesSelector.matches(facts) != rules::Match::Yes) {
                continue;
            }
            const rules::CardFace *graveFace = grave ? serverrules::faceOf(library, card) : nullptr;
            const bool copyable = grave ? (!card->getFaceDown() && card->getCopyOf().isEmpty() && graveFace &&
                                           graveFace->copyFaceFrom.isEmpty() && card->getTokenScript().isEmpty())
                                        : effecthandlers::copyBlockReason(library, card).isEmpty();
            if (copyable) {
                candidates.append(card);
            } else {
                blocked = true;
            }
        }
    }
    return candidates;
}

QList<Server_Card *> preMoveDevourCandidates(const rules::CardScriptLibrary &library,
                                             const rules::EtbDevour &devour,
                                             Server_Player *controller,
                                             const QSet<const Server_Card *> &excludedFromBoard)
{
    QList<Server_Card *> candidates;
    const rules::ValidSelector selector = rules::ValidSelector::parse(devour.selector);
    const Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        if (excludedFromBoard.contains(card) || card->isOfferedTrigger() || !serverrules::exists(card)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            candidates.append(card);
        }
    }
    return candidates;
}

bool evaluatePreMoveTapAndUntap(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const PreMoveEnterItem &item,
                                const rules::CardFace &face,
                                const EnterBatch::AskFn &ask,
                                const QSet<const Server_Card *> &excludedFromBoard,
                                QHash<int, int> &lifeSpentByPlayer,
                                EnterPlan &plan,
                                QString *errorOut)
{
    Server_Player *controller = item.controller;
    const QString prof = EnterBatch::profileKey(face, plan);
    const bool etbVetoed = rules::checkSupport(face).etbVetoed;

    const QString noUntapKey = QStringLiteral("selfDoesntUntap:%1").arg(prof);
    if (!etbVetoed && !plan.usedLines.contains(noUntapKey)) {
        for (const rules::ScriptAbility &r : face.replacements) {
            if (rules::cachedReplacementSpec(face, r).kind == rules::ReplacementSpec::SelfDoesntUntap) {
                plan.doesntUntap = true;
                plan.usedLines.insert(noUntapKey);
                break;
            }
        }
    }

    if (plan.tapDecided) {
        return true;
    }

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const auto factsFn = [&](const Server_Player *holderPlayer, const Server_Card *holder) {
        return projectedFactsOf(library, item, plan, &face, controller == holderPlayer, item.card == holder, holder);
    };
    const bool extTapped = entersTappedByLine(library, live, item.card, controller, excludedFromBoard, factsFn);
    bool extUntappedUnreadable = false;
    const bool extUntapped =
        entersUntappedByLine(library, live, item.card, controller, excludedFromBoard, extUntappedUnreadable, factsFn);

    const QString selfTapKey = QStringLiteral("selfEntersTapped:%1").arg(prof);
    const QString selfUnlessLifeKey = QStringLiteral("selfUnlessLife:%1").arg(prof);
    const QString selfUnlessRevealKey = QStringLiteral("selfUnlessReveal:%1").arg(prof);

    bool selfTapped = false;
    int tapUnlessLife = 0;
    const rules::ReplacementSpec::EnterTapped *tapUnlessReveal = nullptr;
    if (!etbVetoed) {
        for (const rules::ScriptAbility &r : face.replacements) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
            if (spec.kind != rules::ReplacementSpec::SelfEntersTapped) {
                continue;
            }
            const rules::ReplacementSpec::EnterTapped &et = spec.enterTapped;
            if (et.mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife) {
                if (!plan.usedLines.contains(selfUnlessLifeKey) && et.payLife > tapUnlessLife) {
                    tapUnlessLife = et.payLife;
                }
            } else if (et.mode == rules::ReplacementSpec::EnterTapped::UnlessReveal) {
                if (!plan.usedLines.contains(selfUnlessRevealKey) && !tapUnlessReveal) {
                    tapUnlessReveal = &et;
                }
            } else if (!plan.usedLines.contains(selfTapKey) &&
                       selfEnterConditionHolds(et, library, live, controller, item.card, excludedFromBoard,
                                               lifeSpentByPlayer)) {
                selfTapped = true;
            }
        }
    }

    if (!extUntapped && extUntappedUnreadable) {
        if (plan.effectTapped || extTapped || selfTapped || tapUnlessLife > 0 || tapUnlessReveal != nullptr) {
            TapOrderLine unknownLine{1, TapOrderLine::Kind::ExtUntappedUnreadable, QStringLiteral("extUntapUnknown"), 0,
                                     false};
            const auto unknownRes = runTapOrder({plan.effectTapped, 0, false}, {unknownLine});
            if (unknownRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unknown) {
                plan.deferUntappedGap = true;
            }
        }
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return true;
    }

    QList<TapOrderLine> baseLines;
    if (selfTapped) {
        baseLines.append({0, TapOrderLine::Kind::SelfTapped, QStringLiteral("selfTap"), 0, false});
    }
    if (extTapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtTapped, QStringLiteral("extTap"), 0, false});
    }
    if (extUntapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtUntapped, QStringLiteral("extUntap"), 0, false});
    }
    const TapOrderState start{plan.effectTapped, 0, false};
    const int playerId = controller->getPlayerId();
    const QString cardLabel = plan.displayName.isEmpty() ? face.name : plan.displayName;

    if (tapUnlessLife > 0) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const int availableLife = serverrules::payableLife(controller) - lifeSpentByPlayer.value(playerId);
        const bool canPay = controller->hasLifeCounter() && availableLife >= tapUnlessLife;
        QList<TapOrderLine> payLines = baseLines;
        payLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, true});
        const auto payRes = runTapOrder(start, payLines);
        if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
            payRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
            !betterTapState(declineRes.state, payRes.state)) {
            PromptSpec pspec;
            pspec.kind = PromptSpec::UnlessPay;
            pspec.responderId = playerId;
            pspec.min = 1;
            pspec.max = 1;
            pspec.noPromptIfUnanswered = !canPay;
            pspec.text = QStringLiteral("Pay %1 life so %2 enters untapped?").arg(tapUnlessLife).arg(cardLabel);
            pspec.options = {{QStringLiteral("pay"), QStringLiteral("Pay %1 life").arg(tapUnlessLife)},
                             {QStringLiteral("decline"), QStringLiteral("Enter tapped")}};
            QStringList keys;
            if (!ask(pspec, keys)) {
                return false;
            }
            if (!keys.isEmpty()) {
                const bool wantsPay = keys.first() == QLatin1String("pay");
                if (wantsPay && !canPay) {
                    if (errorOut) {
                        *errorOut = QStringLiteral("no longer enough life to pay");
                    }
                    return false;
                }
                if (wantsPay) {
                    plan.payLifeTotal += tapUnlessLife;
                    lifeSpentByPlayer[playerId] += tapUnlessLife;
                    plan.finalTapped = payRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? payRes.state.tapped
                                           : false;
                } else {
                    plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? declineRes.state.tapped
                                           : true;
                }
                plan.usedLines.insert(selfTapKey);
                plan.usedLines.insert(selfUnlessLifeKey);
                plan.usedLines.insert(selfUnlessRevealKey);
                plan.tapDecided = true;
                return true;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return true;
    }

    if (tapUnlessReveal) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const QList<std::pair<QString, QString>> choices =
            revealCandidates(library, controller, tapUnlessReveal->selector);
        if (!choices.isEmpty()) {
            QList<TapOrderLine> revealLines = baseLines;
            revealLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto revealRes = runTapOrder(start, revealLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                revealRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, revealRes.state)) {
                PromptSpec pspec;
                pspec.kind = PromptSpec::UnlessPay;
                pspec.responderId = playerId;
                pspec.min = 1;
                pspec.max = 1;
                pspec.text = QStringLiteral("Reveal a card from your hand so %1 enters untapped?").arg(cardLabel);
                for (const auto &choice : choices) {
                    pspec.options.append({choice.first, choice.second});
                }
                pspec.options.append({QStringLiteral("decline"), QStringLiteral("Enter tapped")});
                QStringList keys;
                if (!ask(pspec, keys)) {
                    return false;
                }
                Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
                Server_Card *shown = nullptr;
                const bool wantsReveal = !keys.isEmpty() && keys.first().startsWith(QLatin1String("reveal:"));
                if (wantsReveal && hand) {
                    bool ok = false;
                    const int handId = keys.first().mid(7).toInt(&ok);
                    shown = ok ? hand->getCard(handId) : nullptr;
                }
                if (wantsReveal && !shown) {
                    if (errorOut) {
                        *errorOut = QStringLiteral("the chosen card is no longer in hand");
                    }
                    return false;
                }
                if (shown) {
                    plan.revealCards.append(shown);
                    plan.finalTapped = revealRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? revealRes.state.tapped
                                           : false;
                } else {
                    plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? declineRes.state.tapped
                                           : true;
                }
                plan.usedLines.insert(selfTapKey);
                plan.usedLines.insert(selfUnlessRevealKey);
                plan.tapDecided = true;
                return true;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return true;
    }

    const auto res = runTapOrder(start, baseLines);
    plan.finalTapped =
        res.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? res.state.tapped : plan.effectTapped;
    plan.usedLines.insert(selfTapKey);
    plan.tapDecided = true;
    return true;
}

void emitPreMoveRefusal(Server_Game *game,
                        Server_Player *controller,
                        const Server_Card *card,
                        const EnterPlan::DeferredNotice &notice,
                        GameEventStorage &ges)
{
    gaplog::recordGap(game, QStringLiteral("pick:enter-choice-manual"), card->getName(), {}, {},
                      QStringLiteral("%1: %2").arg(notice.what, notice.reason), notice.gapBucket);
    Event_GameLogNotice eventNotice;
    eventNotice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    eventNotice.set_card_id(card->getId());
    eventNotice.set_card_name(card->getName().toStdString());
    eventNotice.set_zone_name(ZoneNames::TABLE);
    eventNotice.set_reason(QStringLiteral("%1 by hand: %2").arg(notice.what, notice.reason).toStdString());
    ges.enqueueGameEvent(eventNotice, controller->getPlayerId());
}

} // namespace

EnterPlan EnterPlan::fromEvent(const Server_Game *game, const TriggerEvent &event)
{
    EnterPlan plan;
    plan.card = event.subject;
    plan.zoneChanges = event.subjectZoneChanges;
    plan.token = event.token;
    if (const auto *card = qobject_cast<const Server_Card *>(event.subject.data())) {
        plan.manualTapped = !event.token && game->wasManuallyTappedOnMove(card, event.subjectZoneChanges);
        plan.effectTapped = !plan.manualTapped && card->getTapped();
        plan.backFaceUp = !card->getActiveFace().isEmpty();
        const QMap<int, int> counters = card->getCounters();
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            const QString type = card->getCounterType(it.key());
            if (!type.isEmpty() && it.value() > 0) {
                plan.effectCounters[type] += it.value();
            }
        }
    }
    return plan;
}

QString EnterBatch::profileKey(const rules::CardFace &face, const EnterPlan &plan)
{
    return QStringLiteral("%1#%2#%3").arg(face.name).arg(plan.copyCount).arg(plan.backFaceUp ? 1 : 0);
}

std::optional<PendingResolve> EnterBatch::evaluateCopyOrChoiceOrDevour(Server_Game *game,
                                                                       const rules::CardScriptLibrary &library,
                                                                       Server_Player *controller,
                                                                       Server_Card *card,
                                                                       EnterPlan &plan,
                                                                       GameEventStorage &ges)
{
    if (!plan.etbResetDone) {
        card->resetOnEnterBattlefield();
        plan.etbResetDone = true;
    }
    if (plan.manualFallback || card->getFaceDown()) {
        return std::nullopt;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    if (plan.copyCount >= 16) {
        return std::nullopt;
    }

    // CR 616.1d: update back-face-up status for the profile currently evaluated.
    plan.backFaceUp = !card->getActiveFace().isEmpty();
    const QString prof = profileKey(*face, plan);

    // CR 616.1c: enters-as-a-copy precedes other enter replacements so CR 616.1f re-evaluates the copied profile.
    const QString copyKey = QStringLiteral("copy:%1").arg(prof);
    if (!plan.usedLines.contains(copyKey)) {
        bool settled = false;
        bool refused = false;
        if (std::optional<PendingResolve> q =
                evaluateEtbCopyPrompt(game, library, controller, card, ges, settled, refused)) {
            plan.pendingLineKey = copyKey;
            return q;
        }
        if (settled) {
            plan.usedLines.insert(copyKey);
        }
        if (refused) {
            plan.manualFallback = true;
            return std::nullopt;
        }
    }

    // CR 616.1e: "As ~ enters, choose color / type" precedes effects that read the choice (including Devour/counters).
    const QString chooseKey = QStringLiteral("choose:%1").arg(prof);
    if (!plan.usedLines.contains(chooseKey)) {
        bool settled = false;
        bool refused = false;
        if (std::optional<PendingResolve> q =
                evaluateEtbChoicePrompt(game, library, controller, card, ges, settled, refused)) {
            plan.pendingLineKey = chooseKey;
            return q;
        }
        if (settled) {
            plan.usedLines.insert(chooseKey);
        }
        if (refused) {
            plan.manualFallback = true;
            return std::nullopt;
        }
    }

    // CR 616.1e: Devour sacrifices and counters.
    const QString devourKey = QStringLiteral("devour:%1").arg(prof);
    if (!plan.usedLines.contains(devourKey)) {
        bool settled = false;
        bool refused = false;
        if (std::optional<PendingResolve> q =
                evaluateEtbDevourPrompt(game, library, controller, card, ges, settled, refused)) {
            plan.pendingLineKey = devourKey;
            return q;
        }
        if (settled) {
            plan.usedLines.insert(devourKey);
        }
        if (refused) {
            plan.manualFallback = true;
            return std::nullopt;
        }
    }

    return std::nullopt;
}

std::optional<PendingResolve> EnterBatch::evaluateTapAndUntap(Server_Game *game,
                                                              const rules::CardScriptLibrary &library,
                                                              Server_Player *controller,
                                                              Server_Card *card,
                                                              const rules::CardFace &face,
                                                              const QSet<const Server_Card *> &enteringSet,
                                                              EnterPlan &plan,
                                                              GameEventStorage & /*ges*/)
{
    const QString prof = profileKey(face, plan);
    const bool etbVetoed = rules::checkSupport(face).etbVetoed;

    const QString noUntapKey = QStringLiteral("selfDoesntUntap:%1").arg(prof);
    if (!etbVetoed && !plan.usedLines.contains(noUntapKey)) {
        for (const rules::ScriptAbility &r : face.replacements) {
            if (rules::cachedReplacementSpec(face, r).kind == rules::ReplacementSpec::SelfDoesntUntap) {
                plan.doesntUntap = true;
                plan.usedLines.insert(noUntapKey);
                break;
            }
        }
    }

    if (plan.manualTapped) {
        plan.finalTapped = true;
        plan.tapDecided = true;
        return std::nullopt;
    }
    if (plan.tapDecided) {
        return std::nullopt;
    }

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const bool extTapped = entersTappedByLine(library, live, card, controller, enteringSet);
    bool extUntappedUnreadable = false;
    const bool extUntapped = entersUntappedByLine(library, live, card, controller, enteringSet, extUntappedUnreadable);

    const QString selfTapKey = QStringLiteral("selfEntersTapped:%1").arg(prof);
    const QString selfUnlessLifeKey = QStringLiteral("selfUnlessLife:%1").arg(prof);
    const QString selfUnlessRevealKey = QStringLiteral("selfUnlessReveal:%1").arg(prof);

    bool selfTapped = false;
    int tapUnlessLife = 0;
    const rules::ReplacementSpec::EnterTapped *tapUnlessReveal = nullptr;
    if (!etbVetoed) {
        for (const rules::ScriptAbility &r : face.replacements) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
            if (spec.kind != rules::ReplacementSpec::SelfEntersTapped) {
                continue;
            }
            const rules::ReplacementSpec::EnterTapped &et = spec.enterTapped;
            if (et.mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife) {
                if (!plan.usedLines.contains(selfUnlessLifeKey) && et.payLife > tapUnlessLife) {
                    tapUnlessLife = et.payLife;
                }
            } else if (et.mode == rules::ReplacementSpec::EnterTapped::UnlessReveal) {
                if (!plan.usedLines.contains(selfUnlessRevealKey) && !tapUnlessReveal) {
                    tapUnlessReveal = &et;
                }
            } else if (!plan.usedLines.contains(selfTapKey) &&
                       selfEnterConditionHolds(et, library, live, controller, card, enteringSet)) {
                selfTapped = true;
            }
        }
    }

    // F2-6: unreadable EntersUntappedLine keeps tapping manual (never taps or asks Shock/Snarl).
    if (!extUntapped && extUntappedUnreadable) {
        if (plan.effectTapped || extTapped || selfTapped || tapUnlessLife > 0 || tapUnlessReveal != nullptr) {
            TapOrderLine unknownLine{1, TapOrderLine::Kind::ExtUntappedUnreadable, QStringLiteral("extUntapUnknown"), 0,
                                     false};
            const auto unknownRes = runTapOrder({plan.effectTapped, 0, false}, {unknownLine});
            if (unknownRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unknown) {
                recordUntappedGap(game, card, plan);
            }
        }
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return std::nullopt;
    }

    QList<TapOrderLine> baseLines;
    if (selfTapped) {
        baseLines.append({0, TapOrderLine::Kind::SelfTapped, QStringLiteral("selfTap"), 0, false});
    }
    if (extTapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtTapped, QStringLiteral("extTap"), 0, false});
    }
    if (extUntapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtUntapped, QStringLiteral("extUntap"), 0, false});
    }
    const TapOrderState start{plan.effectTapped, 0, false};

    if (tapUnlessLife > 0) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const bool canPay = controller->hasLifeCounter() && serverrules::payableLife(controller) >= tapUnlessLife;
        if (canPay) {
            QList<TapOrderLine> payLines = baseLines;
            payLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, true});
            const auto payRes = runTapOrder(start, payLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                payRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, payRes.state)) {
                plan.pendingLineKey = selfUnlessLifeKey;
                const int playerId = controller->getPlayerId();
                PendingResolve pending;
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessLife = tapUnlessLife;
                pending.spec.kind = PromptSpec::UnlessPay;
                pending.spec.responderId = playerId;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text =
                    QStringLiteral("Pay %1 life so %2 enters untapped?").arg(tapUnlessLife).arg(card->getName());
                pending.spec.options = {{QStringLiteral("pay"), QStringLiteral("Pay %1 life").arg(tapUnlessLife)},
                                        {QStringLiteral("decline"), QStringLiteral("Enter tapped")}};
                return pending;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return std::nullopt;
    }

    if (tapUnlessReveal) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const QList<std::pair<QString, QString>> choices =
            revealCandidates(library, controller, tapUnlessReveal->selector);
        if (!choices.isEmpty()) {
            QList<TapOrderLine> revealLines = baseLines;
            revealLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto revealRes = runTapOrder(start, revealLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                revealRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, revealRes.state)) {
                plan.pendingLineKey = selfUnlessRevealKey;
                const int playerId = controller->getPlayerId();
                PendingResolve pending;
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessReveal = true;
                pending.spec.kind = PromptSpec::UnlessPay;
                pending.spec.responderId = playerId;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text =
                    QStringLiteral("Reveal a card from your hand so %1 enters untapped?").arg(card->getName());
                for (const auto &choice : choices) {
                    pending.spec.options.append({choice.first, choice.second});
                }
                pending.spec.options.append({QStringLiteral("decline"), QStringLiteral("Enter tapped")});
                return pending;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return std::nullopt;
    }

    const auto res = runTapOrder(start, baseLines);
    plan.finalTapped =
        res.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? res.state.tapped : plan.effectTapped;
    plan.usedLines.insert(selfTapKey);
    plan.tapDecided = true;
    return std::nullopt;
}

void EnterBatch::applyNonInteractive(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     Server_Player *controller,
                                     Server_Card *card,
                                     EnterPlan &plan,
                                     const QSet<const Server_Card *> &enteringSet,
                                     GameEventStorage &ges,
                                     QList<ResolveUndoStep> *undoSteps)
{
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!controller || !table || controller->getConceded() || !table->getCards().contains(card) ||
        card->getFaceDown() || card->isOfferedTrigger()) {
        return;
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return;
    }
    if (!plan.etbResetDone) {
        card->resetOnEnterBattlefield();
        plan.etbResetDone = true;
    }
    if (!plan.tapDecided) {
        evaluateTapAndUntap(game, library, controller, card, *face, enteringSet, plan, ges);
    }

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const QString prof = profileKey(*face, plan);
    const int playerId = controller->getPlayerId();

    // Commit F2-6 tap/untap result silently when overriding effectTapped (EntersUntappedLine vs
    // Tapped$/IntoPlayTapped).
    if (plan.finalTapped) {
        if (!card->getTapped()) {
            enterTapped(controller, card, ges);
        }
    } else if (!plan.manualTapped && card->getTapped()) {
        mutators::setCardTapped(controller, ges, card, false, false);
    }

    // PW-LOYALTY: planeswalker starting loyalty adds onto any arrival/WithCounters loyalty (CR 614.5 usedLines).
    const QString loyaltyKey = QStringLiteral("pwLoyalty:%1").arg(prof);
    if (!plan.usedLines.contains(loyaltyKey) && !face->loyalty.isEmpty() &&
        face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Planeswalker"))) {
        bool loyaltyOk = false;
        const int startLoyalty = face->loyalty.trimmed().toInt(&loyaltyOk);
        if (loyaltyOk && startLoyalty > 0) {
            plan.usedLines.insert(loyaltyKey);
            const int landing = effectsupport::replacedCounterCount(
                library, live, card, controller, QStringLiteral("loyalty"), startLoyalty, controller, enteringSet);
            addCounterDelta(ges, controller, table, card, QStringLiteral("loyalty"), landing, undoSteps);
        }
    }

    const bool etbVetoed = rules::checkSupport(*face).etbVetoed;
    if (!etbVetoed) {
        const QString etbCountersKey = QStringLiteral("etbCounters:%1").arg(prof);
        if (!plan.usedLines.contains(etbCountersKey)) {
            plan.usedLines.insert(etbCountersKey);
            applyEtbCounters(game, library, controller, card, *face, ges, enteringSet);
        }

        // EFFECT-REMEMBERED: RememberedEntersWithCounters adds per replacement source (CR 614.5 usedLines).
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(game, library)) {
            if (!source.remembered.contains(card)) {
                continue;
            }
            for (int rIdx = 0; rIdx < source.lines.size(); ++rIdx) {
                const rules::ScriptAbility &r = source.lines.at(rIdx);
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, r);
                if (spec.kind != rules::ReplacementSpec::RememberedEntersWithCounters) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(library, card, source.controller == controller, false);
                facts.rememberedKnown = true;
                facts.isRemembered = true;
                if (spec.rememberedCounters.validCard.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                for (const QString &counterType : spec.rememberedCounters.counterTypes) {
                    const QString key = QStringLiteral("rememberedCounters:%1:%2:%3")
                                            .arg(reinterpret_cast<quintptr>(source.face))
                                            .arg(rIdx)
                                            .arg(counterType);
                    if (plan.usedLines.contains(key)) {
                        continue;
                    }
                    plan.usedLines.insert(key);
                    const int amount = effectsupport::replacedCounterCount(library, live, card, controller, counterType,
                                                                           spec.rememberedCounters.counterNum,
                                                                           controller, enteringSet);
                    addCounterDelta(ges, controller, table, card, counterType, amount, undoSteps);
                }
            }
        }

        // Vivid and depletion counters attached to SelfEntersTapped apply even when EntersUntappedLine keeps it
        // untapped; keyed by line in usedLines so each applies at most once (CR 614.5).
        for (int rIdx = 0; rIdx < face->replacements.size(); ++rIdx) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
            if (spec.kind == rules::ReplacementSpec::SelfEntersTapped &&
                spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::Unconditional &&
                spec.enterTapped.counterCount > 0) {
                const QString vividKey = QStringLiteral("vividCounters:%1:%2").arg(prof).arg(rIdx);
                if (plan.usedLines.contains(vividKey)) {
                    continue;
                }
                plan.usedLines.insert(vividKey);
                const int amount =
                    effectsupport::replacedCounterCount(library, live, card, controller, spec.enterTapped.counterType,
                                                        spec.enterTapped.counterCount, controller, enteringSet);
                addCounterDelta(ges, controller, table, card, spec.enterTapped.counterType, amount, undoSteps);
            }
        }
    }

    if (plan.doesntUntap && !card->getDoesntUntap()) {
        controller->setCardAttrHelper(ges, playerId, table->getName(), card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
    }
}

bool EnterBatch::planPreMove(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const QList<PreMoveEnterItem> &items,
                             const AskFn &ask,
                             QList<EnterPlan> &outPlans,
                             const QSet<const Server_Card *> &excludedFromBoard,
                             QString *errorOut)
{
    outPlans.clear();
    outPlans.resize(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const PreMoveEnterItem &item = items.at(i);
        EnterPlan &plan = outPlans[i];
        plan.card = item.card;
        plan.zoneChanges = item.card ? item.card->getZoneChanges() : -1;
        plan.token = item.token;
        plan.effectTapped = item.effectTapped;
        plan.effectCounters = item.effectCounters;
        plan.initialFace = item.initialFace;
        plan.tokenScript = item.tokenScript;
        plan.displayName =
            !item.displayName.isEmpty() ? item.displayName : (item.card ? item.card->getName() : item.tokenScript);
        plan.faceDown = item.faceDown;
        plan.backFaceUp = !item.initialFace.isEmpty();
    }

    if (!game || !game->getAutomateCardEffects() || items.isEmpty()) {
        return true;
    }

    // CR 616.1: Ask starting with the active player and proceeding in turn order, and within one player in item order.
    const QList<int> seats =
        game->getSeatOrder().contains(game->getActivePlayer()) ? game->getSeatOrder() : game->getSeatHistory();
    const int active = int(seats.indexOf(game->getActivePlayer()));
    const auto rankOf = [&](const Server_Player *controller) {
        const int seat = controller ? int(seats.indexOf(controller->getPlayerId())) : -1;
        if (seat < 0 || active < 0 || seats.isEmpty()) {
            return 0;
        }
        const int count = int(seats.size());
        return ((game->isTurnOrderReversed() ? active - seat : seat - active) + count) % count;
    };
    QList<int> order;
    order.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        order.append(i);
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return rankOf(items.at(a).controller) < rankOf(items.at(b).controller); });

    // Exclude leaving permanents, permanents already on TABLE from this entering batch, and permanents chosen to
    // devour.
    QSet<const Server_Card *> boardExcluded = excludedFromBoard;
    for (const PreMoveEnterItem &item : items) {
        if (item.card) {
            boardExcluded.insert(item.card);
        }
    }
    QHash<int, int> lifeSpentByPlayer;

    for (const int idx : order) {
        const PreMoveEnterItem &item = items.at(idx);
        EnterPlan &plan = outPlans[idx];
        Server_Player *controller = item.controller;
        if (!controller || controller->getConceded() || plan.faceDown) {
            continue;
        }

        for (;;) {
            const rules::CardFace *face = projectedFaceOf(library, item, plan);
            if (!face || plan.manualFallback || plan.copyCount >= 16) {
                break;
            }
            plan.backFaceUp = !plan.initialFace.isEmpty();
            const QString prof = profileKey(*face, plan);
            const bool etbVetoed = rules::checkSupport(*face).etbVetoed;
            const QString cardLabel = plan.displayName.isEmpty() ? face->name : plan.displayName;

            // CR 616.1c: Copy precedes other ETB replacements and restarts the profile loop (CR 616.1f).
            const QString copyKey = QStringLiteral("copy:%1").arg(prof);
            if (!plan.usedLines.contains(copyKey)) {
                const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
                if (spec.present && !etbVetoed) {
                    if (!spec.isReadable()) {
                        plan.usedLines.insert(copyKey);
                        plan.manualFallback = true;
                        plan.copyManualFallback = true;
                        plan.deferredNotices.append({spec.unsupported.join(QStringLiteral(", ")),
                                                     QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                        break;
                    }
                    bool blocked = false;
                    const QList<Server_Card *> candidates =
                        preMoveCopyCandidates(game, library, spec, controller, item.card, boardExcluded, blocked);
                    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
                    if (candidates.isEmpty()) {
                        plan.usedLines.insert(copyKey);
                        if (blocked) {
                            plan.manualFallback = true;
                            plan.copyManualFallback = true;
                            plan.deferredNotices.append(
                                {grave ? QStringLiteral("the server can't copy what is in a graveyard")
                                       : QStringLiteral("the server can't copy what is on the battlefield"),
                                 QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                            break;
                        }
                    } else {
                        PromptSpec pspec;
                        pspec.kind = PromptSpec::PickCards;
                        pspec.responderId = controller->getPlayerId();
                        pspec.min = spec.optional ? 0 : 1;
                        pspec.max = 1;
                        pspec.text =
                            grave ? QStringLiteral("Choose a card in a graveyard for %1 to enter as a copy of")
                                        .arg(cardLabel)
                                  : QStringLiteral("Choose a permanent for %1 to enter as a copy of").arg(cardLabel);
                        for (const Server_Card *candidate : candidates) {
                            PromptOption o;
                            o.key = preMoveCardKey(candidate);
                            o.label = candidate->getName();
                            o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
                            o.zoneName = candidate->getZone()->getName();
                            o.cardId = candidate->getId();
                            pspec.options.append(o);
                        }
                        QStringList keys;
                        if (!ask(pspec, keys)) {
                            return false;
                        }
                        plan.usedLines.insert(copyKey);
                        if (!keys.isEmpty()) {
                            Server_Card *chosen = nullptr;
                            for (Server_Card *candidate : candidates) {
                                if (preMoveCardKey(candidate) == keys.first()) {
                                    chosen = candidate;
                                    break;
                                }
                            }
                            if (!chosen) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("the chosen permanent can no longer be copied");
                                }
                                return false;
                            }
                            const rules::CardFace *chosenFace = serverrules::printedFaceOf(library, chosen);
                            plan.copySourceCard = !plan.chosenCopyName.isEmpty()
                                                      ? plan.chosenCopyName
                                                      : (item.card ? item.card->getName() : plan.tokenScript);
                            const bool hasCopiedOrFace =
                                !chosen->getCopyOf().isEmpty() || !chosen->getActiveFace().isEmpty();
                            plan.chosenCopyName =
                                (hasCopiedOrFace && chosenFace && library.find(chosenFace->name))
                                    ? chosenFace->name
                                    : (!chosen->getCopyOf().isEmpty() ? chosen->getCopyOf() : chosen->getName());
                            plan.copySourceFace = face->name;
                            ++plan.copyCount;
                            plan.tapDecided = false;
                            if (spec.clone.intoPlayTapped) {
                                plan.effectTapped = true;
                            }
                            continue;
                        }
                    }
                }
                plan.usedLines.insert(copyKey);
            }

            // CR 616.1e: "As ~ enters, choose color / type" precedes Devour and counters.
            const QString chooseKey = QStringLiteral("choose:%1").arg(prof);
            if (!plan.usedLines.contains(chooseKey)) {
                const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(*face);
                if (spec.present && !etbVetoed) {
                    if (!spec.isReadable()) {
                        plan.usedLines.insert(chooseKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append({spec.unsupported.join(QStringLiteral(", ")),
                                                     QStringLiteral("enters with a choice"),
                                                     QStringLiteral("enter-copy")});
                        break;
                    }
                    const QStringList creatureTypes = library.creatureTypes();
                    const rules::ChooseSpec choose = rules::ChooseSpec::parse(spec.link, &creatureTypes);
                    if (!choose.reasons.isEmpty()) {
                        plan.usedLines.insert(chooseKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append({choose.reasons.join(QStringLiteral(", ")),
                                                     QStringLiteral("enters with a choice"),
                                                     QStringLiteral("enter-copy")});
                        break;
                    }
                    const bool isColor = choose.kind == rules::ChooseSpec::Color;
                    if (choose.options.size() == 1) {
                        plan.chosenValues.append({isColor, choose.options.first()});
                    } else {
                        PromptSpec pspec;
                        pspec.kind = PromptSpec::PickMode;
                        pspec.responderId = controller->getPlayerId();
                        pspec.min = 1;
                        pspec.max = 1;
                        pspec.text = isColor ? QStringLiteral("Choose a color for %1").arg(cardLabel)
                                             : QStringLiteral("Choose a type for %1").arg(cardLabel);
                        for (const QString &opt : choose.options) {
                            pspec.options.append({opt, opt});
                        }
                        QStringList keys;
                        if (!ask(pspec, keys)) {
                            return false;
                        }
                        if (keys.isEmpty() || !choose.options.contains(keys.first())) {
                            if (errorOut) {
                                *errorOut = QStringLiteral("the choice is no longer on offer");
                            }
                            return false;
                        }
                        plan.chosenValues.append({isColor, keys.first()});
                    }
                }
                plan.usedLines.insert(chooseKey);
            }

            // CR 616.1e: Devour sacrifices and counters.
            const QString devourKey = QStringLiteral("devour:%1").arg(prof);
            if (!plan.usedLines.contains(devourKey)) {
                rules::EtbDevour devour;
                QString devourUnreadable;
                bool devourSeveral = false;
                for (const QString &kw : face->keywords) {
                    const rules::EtbDevour parsed = rules::EtbDevour::parse(kw);
                    if (!parsed.unsupported.isEmpty()) {
                        devourUnreadable = parsed.unsupported.join(QStringLiteral(", "));
                    } else if (parsed.isValid()) {
                        devourSeveral = devourSeveral || devour.isValid();
                        if (!devour.isValid()) {
                            devour = parsed;
                        }
                    }
                }
                if ((devour.isValid() || !devourUnreadable.isEmpty()) && !etbVetoed) {
                    if (!devour.isValid() || devourSeveral) {
                        plan.usedLines.insert(devourKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append(
                            {devourSeveral ? QStringLiteral("more than one Devour keyword") : devourUnreadable,
                             QStringLiteral("devours"), QStringLiteral("enter-copy")});
                        break;
                    }
                    const QList<Server_Card *> candidates =
                        preMoveDevourCandidates(library, devour, controller, boardExcluded);
                    if (!candidates.isEmpty()) {
                        PromptSpec pspec;
                        pspec.kind = PromptSpec::PickCards;
                        pspec.responderId = controller->getPlayerId();
                        pspec.min = 0;
                        pspec.max = candidates.size();
                        pspec.text = QStringLiteral(
                                         "Sacrifice any number of permanents to devour %1 for %2 (%3 +1/+1 counter(s) "
                                         "each)")
                                         .arg(devour.perCreature)
                                         .arg(cardLabel)
                                         .arg(devour.perCreature);
                        for (const Server_Card *candidate : candidates) {
                            PromptOption o;
                            o.key = preMoveCardKey(candidate);
                            o.label = candidate->getName();
                            o.playerId = controller->getPlayerId();
                            o.zoneName = ZoneNames::TABLE;
                            o.cardId = candidate->getId();
                            pspec.options.append(o);
                        }
                        QStringList keys;
                        if (!ask(pspec, keys)) {
                            return false;
                        }
                        EnterPlan::DevourChoice choice;
                        choice.perCreature = devour.perCreature;
                        for (const QString &key : keys) {
                            Server_Card *match = nullptr;
                            for (Server_Card *candidate : candidates) {
                                if (preMoveCardKey(candidate) == key) {
                                    match = candidate;
                                    break;
                                }
                            }
                            if (!match) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("a chosen permanent can no longer be sacrificed");
                                }
                                return false;
                            }
                            choice.targets.append(match);
                            boardExcluded.insert(match);
                        }
                        if (!choice.targets.isEmpty()) {
                            plan.devourChoices.append(choice);
                            plan.effectCounters[QStringLiteral("+1/+1")] += choice.targets.size() * choice.perCreature;
                        }
                    }
                }
                plan.usedLines.insert(devourKey);
            }

            break;
        }
    }

    for (const int idx : order) {
        const PreMoveEnterItem &item = items.at(idx);
        EnterPlan &plan = outPlans[idx];
        Server_Player *controller = item.controller;
        if (!controller || controller->getConceded() || plan.faceDown) {
            continue;
        }
        if (plan.copyManualFallback) {
            plan.finalTapped = plan.effectTapped;
            plan.tapDecided = true;
            continue;
        }
        if (const rules::CardFace *face = projectedFaceOf(library, item, plan)) {
            if (!evaluatePreMoveTapAndUntap(game, library, item, *face, ask, boardExcluded, lifeSpentByPlayer, plan,
                                            errorOut)) {
                return false;
            }
        }
    }

    return true;
}

void EnterBatch::commitPreMove(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const QList<Server_Card *> &committedCards,
                               const QList<Server_Player *> &controllers,
                               QList<EnterPlan> &plans,
                               GameEventStorage &ges,
                               QList<ResolveUndoStep> &undoSteps,
                               ResolveRecord *recordOut)
{
    if (!game) {
        return;
    }

    QSet<const Server_Card *> enteringSet;
    QList<QPair<QPointer<Server_ArrowTarget>, int>> batchMembers;
    const int count = qMin(committedCards.size(), qMin(controllers.size(), plans.size()));
    for (int i = 0; i < count; ++i) {
        Server_Card *card = committedCards.at(i);
        Server_Player *controller = controllers.at(i);
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        if (card && controller && table && !controller->getConceded() && table->getCards().contains(card)) {
            enteringSet.insert(card);
            batchMembers.append({QPointer<Server_ArrowTarget>(card), card->getZoneChanges()});
        }
    }
    if (enteringSet.isEmpty()) {
        return;
    }

    for (TriggerEvent &ev : game->pendingTriggerEvents) {
        if (ev.kind == rules::TriggerSpec::Event::Entered &&
            enteringSet.contains(qobject_cast<const Server_Card *>(ev.subject.data()))) {
            ev.enterReplaced = true;
        }
    }

    for (int i = 0; i < count; ++i) {
        Server_Card *card = committedCards.at(i);
        Server_Player *controller = controllers.at(i);
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!card || !enteringSet.contains(card) || !table) {
            continue;
        }
        EnterPlan &plan = plans[i];
        plan.card = card;
        plan.zoneChanges = card->getZoneChanges();
        card->setEnteredWith(batchMembers);

        if (card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }

        if (!plan.etbResetDone) {
            card->resetOnEnterBattlefield();
            plan.etbResetDone = true;
        }

        if (!game->getAutomateCardEffects()) {
            continue;
        }

        for (const EnterPlan::DeferredNotice &notice : plan.deferredNotices) {
            emitPreMoveRefusal(game, controller, card, notice, ges);
        }
        if (plan.deferUntappedGap) {
            recordUntappedGap(game, card, plan);
        }

        if (plan.payLifeTotal > 0 && controller->hasLifeCounter()) {
            ResolveUndoStep lifeStep;
            mutators::changeLife(controller, ges, -plan.payLifeTotal, &lifeStep);
            undoSteps.append(lifeStep);
        }

        if (!plan.revealCards.isEmpty()) {
            Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
            QList<Server_Card *> toShow;
            QList<int> ids;
            for (const QPointer<QObject> &ptr : plan.revealCards) {
                if (auto *rc = qobject_cast<Server_Card *>(ptr.data()); hand && rc && hand->getCards().contains(rc)) {
                    toShow.append(rc);
                    ids.append(rc->getId());
                }
            }
            if (!toShow.isEmpty()) {
                controller->revealCards(hand, toShow, ids, false, -1, false, ges);
            }
        }

        if (!plan.chosenCopyName.isEmpty()) {
            rules::EtbCopySpec copySpec;
            const rules::CopySpec *exceptions = nullptr;
            if (!plan.copySourceFace.isEmpty()) {
                if (const rules::CardFace *copySrc = findStoredCopySourceFace(library, plan)) {
                    copySpec = rules::EtbCopySpec::parse(*copySrc);
                    if (copySpec.present && copySpec.isReadable()) {
                        exceptions = &copySpec.clone;
                    }
                }
            }
            effecthandlers::applyCloneCopy(card, controller, plan.chosenCopyName, ges, undoSteps, exceptions);
        }

        for (const auto &[isColor, val] : plan.chosenValues) {
            effecthandlers::applyChoice(card, controller, isColor, val, ges, undoSteps);
        }

        for (const EnterPlan::DevourChoice &dev : plan.devourChoices) {
            QList<QPair<Server_Player *, Server_Card *>> leaving;
            for (const QPointer<QObject> &ptr : dev.targets) {
                if (auto *c = qobject_cast<Server_Card *>(ptr.data()); c && table->getCards().contains(c)) {
                    game->noteSacrificed(c, controller->getPlayerId());
                    leaving.append({controller, c});
                }
            }
            if (leaving.isEmpty()) {
                continue;
            }
            ResolveRecord devourRecord;
            const auto moves =
                creaturedamage::moveZeroToughness(game, library, leaving, devourRecord, ges, controller->getPlayerId());
            undoSteps.append(devourRecord.steps);
            if (recordOut) {
                for (int pid : devourRecord.citysBlessingGrantedTo) {
                    if (!recordOut->citysBlessingGrantedTo.contains(pid)) {
                        recordOut->citysBlessingGrantedTo.append(pid);
                    }
                }
            }
            int devoured = 0;
            for (const auto &move : moves) {
                if (move.moved) {
                    ++devoured;
                } else {
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("%1 stays: %2").arg(move.name, move.reason),
                                        QStringLiteral("sacrificing"), QStringLiteral("enter-copy")},
                                       ges);
                }
            }
            const QString type = QStringLiteral("+1/+1");
            const int amount =
                effectsupport::replacedCounterCount(library, serverrules::livePlayers(game), card, controller, type,
                                                    devoured * dev.perCreature, controller, enteringSet);
            addCounterDelta(ges, controller, table, card, type, amount, &undoSteps);
        }

        if (const rules::CardFace *finalFace = serverrules::faceOf(library, card)) {
            if (!rules::checkSupport(*finalFace).etbVetoed && !plan.manualFallback) {
                card->setEtbReplacementApplied(true);
            }
        }

        applyNonInteractive(game, library, controller, card, plan, enteringSet, ges, &undoSteps);
        if (plan.token) {
            refreshTokenHistory(game, library, card);
        }
    }

    game->refreshEnteredFacts(ges);
}

void EnterBatch::refreshTokenHistory(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     const Server_Card *token)
{
    if (game && token && !token->getFaceDown()) {
        refreshTokenMove(game->editTurnHistory(), library, token);
    }
}

void EnterBatch::run(Server_Game *game, GameEventStorage &ges, bool copiesOnly)
{
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }

    struct PendingItem
    {
        int eventIndex = -1;
        Server_Card *card = nullptr;
        Server_Player *controller = nullptr;
        EnterPlan plan;
        std::optional<PendingResolve> prompt;
    };

    QList<PendingItem> batch;
    for (int i = 0; i < game->pendingTriggerEvents.size(); ++i) {
        TriggerEvent &event = game->pendingTriggerEvents[i];
        if (event.kind != rules::TriggerSpec::Event::Entered || event.enterReplaced) {
            continue;
        }
        auto *card = qobject_cast<Server_Card *>(event.subject.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (event.token && card && !card->getFaceDown()) {
            refreshTokenMove(game->editTurnHistory(), *library, card);
        }
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getFaceDown() || card->isOfferedTrigger()) {
            if (!copiesOnly) {
                event.enterReplaced = true;
            }
            continue;
        }
        PendingItem item;
        item.eventIndex = i;
        item.card = card;
        item.controller = controller;
        item.plan = EnterPlan::fromEvent(game, event);
        batch.append(item);
    }

    if (batch.isEmpty()) {
        return;
    }

    if (copiesOnly) {
        for (PendingItem &item : batch) {
            if (item.card->getEtbReplacementApplied()) {
                continue;
            }
            if (std::optional<PendingResolve> q =
                    evaluateCopyOrChoiceOrDevour(game, *library, item.controller, item.card, item.plan, ges)) {
                item.prompt = q;
            } else if (item.plan.manualFallback) {
                game->getEnterPrompts().noteRefusedPlan(item.plan);
            } else if (const rules::CardFace *face = serverrules::faceOf(*library, item.card);
                       face && !rules::checkSupport(*face).etbVetoed) {
                item.card->setEtbReplacementApplied(true);
            }
        }
        for (const PendingItem &item : batch) {
            if (item.prompt) {
                game->getEnterPrompts().holdPlan(game, item.card, item.plan, item.prompt);
            }
        }
        return;
    }

    QList<PendingItem *> toHold;
    QList<PendingItem *> ready;
    for (PendingItem &item : batch) {
        const QSet<const Server_Card *> enteringSet = enteringWith(game, item.card);
        if (std::optional<EnterPlan> refused =
                game->getEnterPrompts().takeRefusedPlan(item.card, item.plan.zoneChanges)) {
            item.plan = *refused;
        }
        if (!item.card->getEtbReplacementApplied() && !item.plan.manualFallback) {
            item.prompt = evaluateCopyOrChoiceOrDevour(game, *library, item.controller, item.card, item.plan, ges);
        }
        const rules::CardFace *face = serverrules::faceOf(*library, item.card);
        if (!item.prompt && face) {
            if (!rules::checkSupport(*face).etbVetoed && !item.plan.manualFallback) {
                item.card->setEtbReplacementApplied(true);
            }
            if (!item.plan.manualFallback) {
                item.prompt =
                    evaluateTapAndUntap(game, *library, item.controller, item.card, *face, enteringSet, item.plan, ges);
            }
        }
        if (item.prompt) {
            toHold.append(&item);
        } else {
            game->pendingTriggerEvents[item.eventIndex].enterReplaced = true;
            ready.append(&item);
        }
    }

    for (const PendingItem *item : toHold) {
        game->getEnterPrompts().holdPlan(game, item->card, item->plan, item->prompt);
    }

    for (PendingItem *item : ready) {
        const rules::CardFace *face = serverrules::faceOf(*library, item->card);
        if (!face) {
            continue;
        }
        if (!rules::checkSupport(*face).etbVetoed && !item->plan.manualFallback) {
            item->card->setEtbReplacementApplied(true);
        }
        applyNonInteractive(game, *library, item->controller, item->card, item->plan, enteringWith(game, item->card),
                            ges);
    }

    if (!ready.isEmpty()) {
        game->refreshEnteredFacts(ges);
    }
    game->openDeferredEnterPrompt(ges);
}
