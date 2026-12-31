// Zone-move replacements: moveVerdict and automatedMove, split out of effect_support.cpp (#4657).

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

using effecthandlers::nameOf;
using serverrules::faceOf;

namespace effectsupport
{
bool exiledIfLeaves(const Server_Card *card, const Server_Player *controller)
{
    if (!card || !controller || !controller->getGame()) {
        return false;
    }
    for (const EndOfTurnBuff &buff : controller->getGame()->getEotBuffs()) {
        if (buff.exileIfLeaves && buff.targetPlayerId == controller->getPlayerId() &&
            buff.targetCardId == card->getId()) {
            return true;
        }
    }
    return false;
}

QString planMoveFollowUp(MoveVerdict &verdict, const MoveFollowUpPlanner &planFollowUp)
{
    if (verdict.followUp.svar.isEmpty() && verdict.followUp.counterType.isEmpty()) {
        return {};
    }
    if (!planFollowUp) {
        verdict.blocker = verdict.redirector; // the caller has no way to run the second link
        return QStringLiteral("this replacement has a follow-up the caller cannot run");
    }
    const QString reason = planFollowUp(verdict.followUp);
    if (!reason.isEmpty()) {
        verdict.blocker = verdict.redirector;
    }
    return reason;
}

bool exileRedirect(const MoveVerdict &verdict)
{
    return !verdict.blocker && verdict.redirector && verdict.zone == QLatin1String(ZoneNames::EXILE);
}

bool selfExileRedirect(const MoveVerdict &verdict, const Server_Card *card, const Server_Player *controller)
{
    return card && exileRedirect(verdict) && verdict.redirector == card &&
           (card->isUnearthed() || exiledIfLeaves(card, controller)) && verdict.followUp.svar.isEmpty() &&
           verdict.followUp.counterType.isEmpty() && !verdict.shuffle && !verdict.madness;
}

bool madnessExile(const MoveVerdict &verdict, const Server_Card *card, bool requireMadnessFlag)
{
    return exileRedirect(verdict) && verdict.redirector == card && (!requireMadnessFlag || verdict.madness);
}

QString moveProhibitedRefusal(const Server_Card *card,
                              bool sacrifice,
                              const QString &destination,
                              Server_Player *causePlayer,
                              bool causeTriggered,
                              bool forCost)
{
    if (!card) {
        return {};
    }
    if (sacrifice) {
        if (!serverrules::canSacrifice(card, forCost, causePlayer, causeTriggered)) {
            return QStringLiteral("%1 can't be sacrificed%2; resolve it by hand")
                .arg(nameOf(card), causeTriggered && !forCost ? QStringLiteral(" by a triggered ability") : QString());
        }
        return {};
    }
    if (forCost || (destination != QLatin1String("Exile") && destination != QLatin1String(ZoneNames::EXILE))) {
        return {};
    }
    if (!serverrules::canExile(card, causePlayer, causeTriggered)) {
        return QStringLiteral("%1 can't be exiled%2; resolve it by hand")
            .arg(nameOf(card), causeTriggered ? QStringLiteral(" by a triggered ability") : QString());
    }
    return {};
}

CostMoveJudgement costMoveRefusal(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *card,
                                  Server_Player *payer,
                                  const QString &origin,
                                  const QString &destination,
                                  bool allowExile,
                                  bool lookUpOwner)
{
    CostMoveJudgement out;
    Server_Player *owner = payer;
    if (lookUpOwner) {
        owner = nullptr;
        out.ownerProblem = findOwner(game, card, payer, owner);
        if (!out.ownerProblem.isEmpty()) {
            return out;
        }
    }
    AutomatedMoveOptions options;
    options.forCost = true;
    out.verdict =
        automatedMove(library, serverrules::livePlayers(game), card, payer, owner, origin, destination, options)
            .verdict;
    if (out.verdict.blocker) {
        out.culprit = out.verdict.blocker;
    } else if (out.verdict.redirector && !(allowExile && out.verdict.zone == QLatin1String(ZoneNames::EXILE))) {
        out.culprit = out.verdict.redirector;
    }
    return out;
}

MoveVerdict moveVerdict(const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &players,
                        const Server_Card *affected,
                        const Server_Player *affectedController,
                        const Server_Player *affectedOwner,
                        const QString &origin,
                        const QString &destination,
                        DiscardCause cause,
                        bool cycled,
                        const MoveFollowUpPlanner &planFollowUp,
                        int causeControllerId,
                        bool foundSearching)
{
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (!players.isEmpty() && players.first()->getGame()) {
        evalScope.emplace(players.first()->getGame(), library);
    }
    MoveVerdict verdict;
    verdict.blocker =
        firstBlocker(library, players, rules::ReplacementSpec::MoveEvent, affected, origin, destination, false);
    const bool leaving = origin == QLatin1String("Battlefield") && destination != QLatin1String("Exile") && affected &&
                         (affected->isUnearthed() || exiledIfLeaves(affected, affectedController));
    if (!verdict.blocker && leaving && destination != QLatin1String("Graveyard")) {
        verdict.redirector = affected;
        verdict.zone = QString::fromLatin1(ZoneNames::EXILE);
        return verdict;
    }
    if (verdict.blocker) {
        return verdict;
    }
    const bool toGraveyard = destination == QLatin1String("Graveyard");
    // C1-1: with a scope active, no replacement line anywhere in these events means neither scan below can find one.
    bool noReplacementForEvents = false;
    if (!players.isEmpty() && players.first()->getGame()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureReplacementIndex(*cache);
            noReplacementForEvents = (rules::ReplacementSpec::MoveEvent & cache->replacementEventsMask) == 0;
        }
    }
    // F2-5: every line that would send the card somewhere (CR 616.1: all in class 5, each applies to the move and
    // replaces it, so each gives one result); equal results count once. A Moved body (S2a1) applies to any move its
    // line matches, a graveyard redirect only to a move to a graveyard.
    QList<MoveChoice> results;
    auto addResult = [&results, &verdict](
                         const Server_Card *redirector, const QString &zone, int position, bool madness,
                         bool replaceSame, bool shuffle = false, const MoveFollowUp &followUp = {}, int effectId = -1,
                         bool retiresEffect = false, bool exiledWithEffect = false, int controllerId = -1) {
        for (MoveChoice &have : results) {
            // An Effect's link (ExiledWith), its retirement and which Effect it is change what the move does beyond
            // where the card lands, so such lines are separate results the affected player orders (CR 616.1).
            // A follow-up runs for its line's controller ("You"), so the same follow-up held by two different
            // players' permanents (two Opposition Agents) is two results too.
            const auto controllerOf = [](const Server_Card *holder) {
                return holder && holder->getZone() ? holder->getZone()->getPlayer() : nullptr;
            };
            const bool sameFollowUpController =
                have.followUp.svar.isEmpty() || followUp.svar.isEmpty() ||
                (have.controllerId >= 0 && controllerId >= 0
                     ? have.controllerId == controllerId
                     : controllerOf(have.followUp.source) == controllerOf(followUp.source));
            if (have.zone == zone && have.libraryPosition == position && have.madness == madness &&
                have.shuffle == shuffle && have.effectId == effectId && have.retiresEffect == retiresEffect &&
                have.exiledWithEffect == exiledWithEffect && sameFollowUpController) {
                if (have.followUp.svar != followUp.svar || have.followUp.counterType != followUp.counterType) {
                    verdict.blocker = redirector; // two lines with different follow-ups: not decided here
                }
                if (replaceSame) {
                    have.redirector = redirector;
                }
                return;
            }
        }
        MoveChoice result;
        result.redirector = redirector;
        result.zone = zone;
        result.libraryPosition = position;
        result.shuffle = shuffle;
        result.madness = madness;
        result.followUp = followUp;
        result.effectId = effectId;
        result.retiresEffect = retiresEffect;
        result.exiledWithEffect = exiledWithEffect;
        result.controllerId = controllerId;
        results.append(result);
    };
    // DISCARD-LIBRARY: the holder of an optional line that applies; the owner may decline it (the card then goes to the
    // graveyard).
    const Server_Card *optionalHolder = nullptr;
    // One replacement line held by @p holder (a permanent, or for an effect the card whose script made it) that
    // @p p controls. Returns true when the verdict is settled (a blocker was set).
    auto consider = [&](Server_Player *p, const Server_Card *holder, const rules::CardFace &face,
                        const rules::ScriptAbility &r, bool fromEffect,
                        const QList<const Server_Card *> *remembered = nullptr, int rememberedCount = 0,
                        int effectId = -1) {
        const rules::ReplacementSpec spec = rules::cachedReplacementSpec(face, r);
        const bool graveyard = spec.kind == rules::ReplacementSpec::GraveyardRedirect;
        const bool body = spec.kind == rules::ReplacementSpec::MoveBodyLine;
        if ((!graveyard && !body) || !spec.matchesMove(origin, destination)) {
            return false;
        }
        if (graveyard && spec.redirect.activeInHand) {
            return false; // the card's own hand line: read from the hand below, never from the battlefield
        }
        // The two redirect shapes read the same fields; a Moved body also says where it sends the card and how.
        const bool selfOnly = graveyard ? spec.redirect.selfOnly : spec.moveBody.selfOnly;
        const bool excludeHolder = graveyard ? spec.redirect.excludeHolder : spec.moveBody.excludeHolder;
        const rules::ValidSelector &validCard = graveyard ? spec.redirect.validCard : spec.moveBody.validCard;
        const QString &dest = graveyard ? spec.redirect.newDestination : spec.moveBody.newDestination;
        const int position = graveyard ? spec.redirect.libraryPosition : spec.moveBody.libraryPosition;
        const bool shuffle = body && spec.moveBody.shuffle;
        if (body && spec.moveBody.notCycled && cycled) {
            return false;
        }
        if (body && spec.moveBody.foundSearching && !foundSearching) {
            return false; // `FoundSearchingLibrary$ True`: only the card a library search found
        }
        if (body && spec.moveBody.exiledWithEffectSource && !fromEffect) {
            verdict.blocker = holder; // the link is the Effect's: a permanent's own line has none to write
            return true;
        }
        if (body && spec.moveBody.notFizzled && cause == DiscardCause::Countered) {
            return false; // `Fizzle$ False`: a countered or fizzled spell is not redirected
        }
        if (graveyard && spec.redirect.opponentCauseOnly && causeControllerId == p->getPlayerId()) {
            return false; // its controller's own spell or ability made the discard
        }
        if (graveyard && spec.redirect.effectDiscardOnly) {
            // Only a card leaving a hand can be discarded; whether an effect makes it is the caller's to say.
            if (origin != QLatin1String("Hand")) {
                return false;
            }
            if (cause != DiscardCause::Effect || (spec.redirect.opponentCauseOnly && causeControllerId < 0)) {
                verdict.blocker = holder; // a cost, or a caller that can't tell: by hand
                return true;
            }
        }
        if (body && spec.moveBody.castMayPlay) {
            // CAST-VIA-MAYPLAY: the line applies to the spell only when this holder's own play permission let it be
            // cast ("a spell cast this way"): the cast's noted sources name the granting permanents and Effects.
            Server_Game *castGame = p ? p->getGame() : nullptr;
            const QList<const Server_Card *> sources =
                castGame && affected ? castGame->getPlayBook().castSourcesOf(affected) : QList<const Server_Card *>();
            if (!sources.contains(holder)) {
                return false;
            }
            if (sources.size() > 1) {
                // Several permissions would have allowed this cast and the notes don't say which one was used.
                verdict.blocker = holder;
                return true;
            }
        }
        if (selfOnly) {
            if (fromEffect || holder != affected) {
                return false;
            }
        } else {
            if (excludeHolder) {
                if (fromEffect) {
                    verdict.blocker = holder; // "another" has no holder to be other than: by hand
                    return true;
                }
                if (holder == affected) {
                    return false; // "another creature": never the line's own permanent
                }
            }
            // A global line: the card is judged as the line's controller sees it, with the line's holder as the
            // source its source-relative words name (`OwnedBy Player.EnchantedBy`: the player the holder enchants).
            rules::CardFacts facts = serverrules::factsOf(library, affected, affectedController == p, false, false,
                                                          fromEffect ? nullptr : holder);
            facts.ownerKnown = affectedOwner != nullptr;
            facts.youOwn = affectedOwner == p;
            if (affectedOwner) {
                facts.ownerId = affectedOwner->getPlayerId();
            }
            if (validCard.readsDamagedBy()) {
                // DAMAGED-BY: this turn's damage history, with the line's holder as `Self` and the remembered
                // cards (an Effect-held line) read by `Remembered`.
                serverrules::fillDamagedByFacts(facts, library, p->getGame(), affected, -1, holder, -1, remembered);
            }
            if (fromEffect) {
                // EFFECT-REMEMBERED: `ValidCard$ <Type>.IsRemembered` is judged against the effect's own set.
                facts.rememberedKnown = true;
                facts.isRemembered = remembered && remembered->contains(affected);
            }
            const rules::Match match = validCard.matches(facts);
            if (match == rules::Match::Unknown) {
                verdict.blocker = holder; // can't tell whether it applies
                return true;
            }
            if (match == rules::Match::No) {
                return false;
            }
        }
        // A once-only line ends its Effect after one card. With one stored card that card is then a new object and the
        // line no longer matches it; with more, the server has nothing that ends the Effect.
        if (body && r.has(QStringLiteral("RetiresEffect")) && rememberedCount > 1) {
            verdict.blocker = holder;
            return true;
        }
        const QString zone = dest == QLatin1String("Exile")     ? QString::fromLatin1(ZoneNames::EXILE)
                             : dest == QLatin1String("Hand")    ? QString::fromLatin1(ZoneNames::HAND)
                             : dest == QLatin1String("Library") ? QString::fromLatin1(ZoneNames::DECK)
                                                                : QString();
        if (zone.isEmpty()) {
            verdict.blocker = holder; // a destination the server can't send the card to
            return true;
        }
        // A redirect to the zone the card is already going to changes nothing (the position is only known for a
        // library move, where it can still matter, so a library redirect is kept). A `FoundSearchingLibrary$` line
        // still runs its follow-up (Opposition Agent's play permission) when the search already exiles the card.
        if (dest == destination && dest != QLatin1String("Library") &&
            !(foundSearching && body && spec.moveBody.foundSearching)) {
            return false;
        }
        MoveFollowUp followUp;
        if (body && spec.moveBody.hasFollowUp()) {
            followUp.face = &face;
            followUp.svar = spec.moveBody.followUpSvar;
            followUp.source = holder;
            followUp.moved = affected;
            followUp.counterType = spec.moveBody.counterType;
            followUp.counterAmount = spec.moveBody.counterAmount;
        }
        addResult(holder, zone, dest == QLatin1String("Library") ? position : 0, false, false, shuffle, followUp,
                  fromEffect && body ? effectId : -1, body && r.has(QStringLiteral("RetiresEffect")),
                  body && spec.moveBody.exiledWithEffectSource, p ? p->getPlayerId() : -1);
        if (verdict.blocker) {
            return true;
        }
        if (graveyard && spec.redirect.reveal) {
            for (MoveChoice &have : results) {
                have.reveal = have.reveal || have.redirector == holder;
            }
        }
        if (graveyard && spec.redirect.optional) {
            if (optionalHolder) {
                verdict.blocker = holder; // two optional lines: not decided here
                return true;
            }
            optionalHolder = holder;
        }
        return false;
    };
    for (Server_Player *p : noReplacementForEvents ? QList<Server_Player *>() : players) {
        for (const Server_Card *permanent : serverrules::permanentsOf(p)) {
            if (permanent->getFaceDown()) {
                continue;
            }
            const rules::CardFace *printed = serverrules::printedFaceOf(library, permanent);
            if (!printed || printed->replacements.isEmpty()) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, permanent);
            for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (consider(p, permanent, *face, r, false)) {
                    return verdict;
                }
            }
        }
    }
    // A spell leaving the stack (countered, fizzled) is not on the table, so its own self-replacement ("If CARDNAME
    // would be put into a graveyard from anywhere, exile it instead": Disturb's back face) is read from its face here.
    // (The replacement index covers only the table and command zone, so its "none" answer does not apply to the stack.)
    if (affected && origin == QLatin1String("Stack") && !affected->getFaceDown() && affected->getZone()) {
        auto *holderPlayer = qobject_cast<Server_Player *>(affected->getZone()->getPlayer());
        const rules::CardFace *ownFace = holderPlayer ? faceOf(library, affected) : nullptr;
        for (const rules::ScriptAbility &r : ownFace ? ownFace->replacements : QList<rules::ScriptAbility>()) {
            if (consider(holderPlayer, affected, *ownFace, r, false)) {
                return verdict;
            }
        }
    }
    // FX-REPL: the replacement lines of resolved Effects count beside the permanents' own.
    if (!noReplacementForEvents && !players.isEmpty() && players.first()->getGame()) {
        for (const serverrules::EffectReplacementSource &source :
             serverrules::effectReplacementSources(players.first()->getGame(), library)) {
            for (const rules::ScriptAbility &r : source.lines) {
                if (consider(source.controller, source.card, *source.face, r, true, &source.remembered,
                             source.rememberedCount, source.effectId)) {
                    return verdict;
                }
            }
        }
    }
    // CAST-VIA-MAYPLAY: the resolving spell's own Moved lines read the stack move (Eelectrocute: "if you cast it
    // this way and it would be put into your graveyard, exile it instead"). The spell is not a battlefield permanent
    // and holds no Effect, so the scans above never reach its face.
    if (affected && affectedController && origin == QLatin1String("Stack") && affected->getZone() &&
        affected->getZone()->getName() == QLatin1String(ZoneNames::STACK) && !affected->getFaceDown()) {
        const rules::CardFace *face = faceOf(library, affected);
        for (const rules::ScriptAbility &r : face ? face->replacements : QList<rules::ScriptAbility>()) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*face, r);
            if (!spec.moveBody.castMayPlay) {
                continue; // only the may-play cast shape is judged here; the other self lines stay where they are
            }
            if (consider(const_cast<Server_Player *>(affectedController), affected, *face, r, false)) {
                return verdict;
            }
        }
    }
    // DISCARD-BATTLEFIELD (Dodecapod): "if a spell or ability an opponent controls causes you to discard CARDNAME, put
    // it onto the battlefield instead". Only an effect discard by the card's opponent replaces; a cost, a cleanup or
    // cycling discard, or the owner's own effect, does not. The server can't enter the card from a discard step yet,
    // so a discard that does match is refused (by hand) rather than sent to the graveyard.
    if (toGraveyard && affected && origin == QLatin1String("Hand") && !affected->getFaceDown() &&
        cause == DiscardCause::Effect) {
        const rules::CardFace *ownFace = faceOf(library, affected);
        for (const rules::ScriptAbility &r : ownFace ? ownFace->replacements : QList<rules::ScriptAbility>()) {
            const rules::ReplacementSpec spec = rules::cachedReplacementSpec(*ownFace, r);
            if (spec.kind != rules::ReplacementSpec::GraveyardRedirect || !spec.redirect.activeInHand ||
                !spec.redirect.enterBattlefield) {
                continue;
            }
            if (causeControllerId >= 0 && affectedOwner && causeControllerId == affectedOwner->getPlayerId()) {
                continue; // the owner's own spell or ability
            }
            verdict.blocker = affected;
            return verdict;
        }
    }
    if (toGraveyard) {
        // KW-MADNESS (CR 702.35a): a card with madness that would be discarded is exiled instead, the card's own
        // replacement from the hand. It differs from another exile in what its owner may do next (cast it).
        if (affected && origin == QLatin1String("Hand") && !affected->getFaceDown()) {
            const rules::CardFace *madnessFace = faceOf(library, affected);
            if (madnessFace && rules::AltCastSpec::firstSupported(*madnessFace, rules::AltCastSpec::Madness).kind !=
                                   rules::AltCastSpec::None) {
                addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, true, false);
            }
        }
        // ALT-S2: an unearthed permanent that would go to the graveyard is exiled instead (the card's own replacement).
        if (affected && affected->isUnearthed() && origin == QLatin1String("Battlefield")) {
            addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, false, true);
        }
        // DAMAGE-PARAMS: a permanent marked by `ReplaceDyingDefined$` (EndOfTurnBuff::exileIfDies, until end of turn),
        // one with a finality counter, or one granted "exile it instead" that would die is exiled instead. These are
        // not self-replacement effects (CR 616.1a): they rank with every other line.
        if (affected && affectedController && affectedController->getGame() && origin == QLatin1String("Battlefield")) {
            bool dying = false;
            for (const EndOfTurnBuff &buff : affectedController->getGame()->getEotBuffs()) {
                dying = dying || (buff.exileIfDies && buff.targetPlayerId == affectedController->getPlayerId() &&
                                  buff.targetCardId == affected->getId());
            }
            const int finalityId = affected->counterIdForType(QStringLiteral("finality"));
            const bool finality = finalityId >= 0 && affected->getCounter(finalityId) > 0;
            dying = dying || leaving || finality;
            if (dying) {
                addResult(affected, QString::fromLatin1(ZoneNames::EXILE), 0, false, false);
            }
        }
    }
    if (optionalHolder) {
        // The owner may decline: then the card goes to the graveyard. Beside any other result the order of the
        // replacements would matter, so that stays manual.
        if (results.size() != 1) {
            verdict.blocker = optionalHolder;
            return verdict;
        }
        addResult(optionalHolder, QString::fromLatin1(ZoneNames::GRAVE), 0, false, false);
    }
    if (results.size() == 1) {
        verdict.redirector = results.first().redirector;
        verdict.zone = results.first().zone;
        verdict.libraryPosition = results.first().libraryPosition;
        verdict.shuffle = results.first().shuffle;
        verdict.madness = results.first().madness;
        verdict.reveal = results.first().reveal;
        verdict.followUp = results.first().followUp;
        verdict.effectId = results.first().effectId;
        verdict.retiresEffect = results.first().retiresEffect;
        verdict.exiledWithEffect = results.first().exiledWithEffect;
        planMoveFollowUp(verdict, planFollowUp);
    } else if (results.size() > 1) {
        // CR 616.1: no line comes first by rule (all rank equally) and the results differ: the affected player picks.
        for (MoveChoice &each : results) {
            each.label = each.madness ? QStringLiteral("Exile it, and its owner may cast it for its madness cost")
                         : each.zone == QLatin1String(ZoneNames::EXILE) ? QStringLiteral("Exile it")
                         : each.zone == QLatin1String(ZoneNames::GRAVE)
                             ? QStringLiteral("Put it into its owner's graveyard")
                         : each.zone == QLatin1String(ZoneNames::HAND) ? QStringLiteral("Return it to its owner's hand")
                         : each.shuffle             ? QStringLiteral("Shuffle it into its owner's library")
                         : each.libraryPosition < 0 ? QStringLiteral("Put it on the bottom of its owner's library")
                                                    : QStringLiteral("Put it on top of its owner's library");
            if (!each.followUp.svar.isEmpty()) {
                each.label += QStringLiteral(" and run its extra effect");
            }
            if (each.exiledWithEffect && each.redirector) {
                each.label += QStringLiteral(" (exiled with %1)").arg(each.redirector->getName());
            } else if (!each.followUp.svar.isEmpty() && each.followUp.source) {
                // Results that differ only in whose line runs the follow-up name the line's holder and controller.
                const Server_AbstractPlayer *holderController =
                    each.followUp.source->getZone() ? each.followUp.source->getZone()->getPlayer() : nullptr;
                each.label += holderController && holderController->getUserInfo()
                                  ? QStringLiteral(" (%1's %2)")
                                        .arg(QString::fromStdString(holderController->getUserInfo()->name()),
                                             each.followUp.source->getName())
                                  : QStringLiteral(" (%1)").arg(each.followUp.source->getName());
            }
        }
        verdict.choices = results;
        verdict.blocker = results.first().redirector; // a caller that can't ask refuses
    }
    return verdict;
}

AutomatedMoveResult automatedMove(const rules::CardScriptLibrary &library,
                                  const QList<Server_Player *> &players,
                                  const Server_Card *affected,
                                  const Server_Player *affectedController,
                                  const Server_Player *affectedOwner,
                                  const QString &origin,
                                  const QString &destination,
                                  const AutomatedMoveOptions &options)
{
    AutomatedMoveResult out;
    out.verdict =
        moveVerdict(library, players, affected, affectedController, affectedOwner, origin, destination, options.cause,
                    options.cycled, options.planFollowUp, options.causeControllerId, options.foundSearching);
    out.hadChoices = out.verdict.choices.size() >= 2;

    // #4353: CantExile / CantSacrifice for a move of a permanent (a cost checks only the cost forms).
    auto refuseIfProhibited = [&](bool checkSacrifice, bool checkExile) {
        if (!affected || origin != QLatin1String("Battlefield")) {
            return false;
        }
        Server_Game *game = affected->getZone() && affected->getZone()->getPlayer()
                                ? affected->getZone()->getPlayer()->getGame()
                                : nullptr;
        if (!game && !players.isEmpty() && players.first()) {
            game = players.first()->getGame();
        }
        const bool causeTriggered =
            options.causeTriggeredKnown ? options.causeTriggered : (game && game->isResolvingTriggered());
        Server_Player *causePlayer = options.causePlayer;
        if (!causePlayer) {
            int causeId = options.causeControllerId >= 0 ? options.causeControllerId
                                                         : (game ? game->getResolvingControllerId() : -1);
            if (causeId >= 0) {
                for (Server_Player *p : players) {
                    if (p && p->getPlayerId() == causeId) {
                        causePlayer = p;
                        break;
                    }
                }
                if (!causePlayer && game) {
                    causePlayer = qobject_cast<Server_Player *>(game->getPlayers().value(causeId, nullptr));
                }
            }
        }
        QString refusal;
        if (checkSacrifice && options.sacrifice) {
            refusal = moveProhibitedRefusal(affected, true, QStringLiteral("Graveyard"), causePlayer, causeTriggered,
                                            options.forCost);
        }
        if (refusal.isEmpty() && checkExile && !options.forCost) {
            refusal = moveProhibitedRefusal(affected, false, QStringLiteral("Exile"), causePlayer, causeTriggered,
                                            options.forCost);
        }
        if (!refusal.isEmpty()) {
            out.prohibited = true;
            out.refusal = refusal;
            out.verdict.blocker = affected;
            out.verdict.redirector = nullptr;
            out.verdict.zone.clear();
            out.verdict.followUp = MoveFollowUp();
            out.verdict.choices.clear();
            return true;
        }
        return false;
    };

    bool allChoicesExile = !out.verdict.choices.isEmpty();
    for (const MoveChoice &choice : out.verdict.choices) {
        if (choice.zone != QLatin1String(ZoneNames::EXILE)) {
            allChoicesExile = false;
            break;
        }
    }
    const bool wouldExileBeforeChoice =
        destination == QLatin1String("Exile") || out.verdict.zone == QLatin1String(ZoneNames::EXILE) || allChoicesExile;
    if (refuseIfProhibited(true, wouldExileBeforeChoice)) {
        return out;
    }

    if (out.verdict.choices.size() >= 2) {
        const MoveChoice &first = out.verdict.choices.first();
        const auto sameDestination = [](const MoveChoice &a, const MoveChoice &b) {
            return a.zone == b.zone && a.libraryPosition == b.libraryPosition && a.shuffle == b.shuffle &&
                   a.madness == b.madness && a.reveal == b.reveal;
        };
        bool same = true;
        int consequenceCount = 0;
        int consequenceController = -2;
        int picked = -1;
        for (int i = 0; i < out.verdict.choices.size(); ++i) {
            const MoveChoice &choice = out.verdict.choices.at(i);
            same = same && sameDestination(first, choice);
            const bool consequence = choice.effectId >= 0 || choice.retiresEffect || choice.exiledWithEffect ||
                                     !choice.followUp.svar.isEmpty() || !choice.followUp.counterType.isEmpty() ||
                                     choice.followUp.source;
            if (!consequence) {
                continue;
            }
            ++consequenceCount;
            if (picked < 0) {
                picked = i;
                consequenceController = choice.controllerId;
            }
        }
        const bool extraBelongsToChooser = consequenceCount == 0 || (consequenceCount == 1 && options.chooserId >= 0 &&
                                                                     consequenceController == options.chooserId);
        if (same && extraBelongsToChooser) {
            // Every result sends the card to the same kind of place and at most one extra consequence belongs to the
            // chooser (or there is none): use that result without asking (keeping the richest one when there is one).
            const MoveChoice chosen = out.verdict.choices.at(picked < 0 ? 0 : picked);
            out.verdict.redirector = chosen.redirector;
            out.verdict.zone = chosen.zone;
            out.verdict.libraryPosition = chosen.libraryPosition;
            out.verdict.shuffle = chosen.shuffle;
            out.verdict.madness = chosen.madness;
            out.verdict.reveal = chosen.reveal;
            out.verdict.followUp = chosen.followUp;
            out.verdict.effectId = chosen.effectId;
            out.verdict.retiresEffect = chosen.retiresEffect;
            out.verdict.exiledWithEffect = chosen.exiledWithEffect;
            out.verdict.blocker = nullptr;
            out.verdict.choices.clear();
            if (out.verdict.zone == QLatin1String(ZoneNames::EXILE) && refuseIfProhibited(false, true)) {
                return out;
            }
            planMoveFollowUp(out.verdict, options.planFollowUp);
        } else if (options.ask && options.chooserId >= 0 &&
                   (!options.mayAskChoice || options.mayAskChoice(out.verdict))) {
            if (!askMoveChoice(out.verdict, affected, options.chooserId, options.hidden, options.ask,
                               options.searchSearcherId)) {
                out.pending = true;
                return out; // the question is waiting; the blocker and choices stay
            }
            if (out.verdict.zone == QLatin1String(ZoneNames::EXILE) && refuseIfProhibited(false, true)) {
                return out;
            }
            planMoveFollowUp(out.verdict, options.planFollowUp);
        }
    }
    if (out.verdict.blocker && out.refusal.isEmpty()) {
        out.refusal = QStringLiteral("%1 changes where cards go; resolve it by hand").arg(nameOf(out.verdict.blocker));
    }
    return out;
}

bool isPublicCard(const Server_Card *card)
{
    Server_CardZone *zone = card->getZone();
    if (!zone || card->getFaceDown()) {
        return !card->getFaceDown();
    }
    const QString name = zone->getName();
    if (name == QLatin1String(ZoneNames::DECK)) {
        return zone->getAlwaysRevealTopCard() && !zone->getCards().isEmpty() && zone->getCards().first() == card;
    }
    if (name == QLatin1String(ZoneNames::HAND)) {
        return zone->staticRevealedCardIds().contains(card->getId());
    }
    return name != QLatin1String(ZoneNames::SIDEBOARD);
}

bool askMoveChoice(MoveVerdict &verdict,
                   const Server_Card *card,
                   int chooserId,
                   bool hidden,
                   const std::function<bool(const PromptSpec &, QStringList &)> &ask,
                   int searchSearcherId)
{
    if (verdict.choices.size() < 2) {
        return true;
    }
    PromptSpec spec;
    spec.kind = PromptSpec::PickMode;
    spec.responderId = chooserId;
    spec.searchSearcherId = searchSearcherId;
    spec.min = 1;
    spec.max = 1;
    spec.hidesAmounts = hidden; // everyone but the chooser sees only a generic line, never the card's name
    spec.text = hidden || !card ? QStringLiteral("Choose which replacement effect applies")
                                : QStringLiteral("Choose which replacement effect applies to %1").arg(card->getName());
    for (int i = 0; i < verdict.choices.size(); ++i) {
        PromptOption option;
        option.key = QStringLiteral("m%1").arg(i);
        option.label = verdict.choices.at(i).label;
        option.playerId = chooserId;
        spec.options.append(option);
    }
    QStringList keys;
    if (!ask(spec, keys)) {
        return false;
    }
    const int index = keys.size() == 1 ? keys.first().mid(1).toInt() : -1;
    if (index < 0 || index >= verdict.choices.size()) {
        return false;
    }
    const MoveChoice picked = verdict.choices.at(index);
    verdict.redirector = picked.redirector;
    verdict.zone = picked.zone;
    verdict.libraryPosition = picked.libraryPosition;
    verdict.shuffle = picked.shuffle;
    verdict.madness = picked.madness;
    verdict.reveal = picked.reveal;
    verdict.followUp = picked.followUp;
    verdict.effectId = picked.effectId;
    verdict.retiresEffect = picked.retiresEffect;
    verdict.exiledWithEffect = picked.exiledWithEffect;
    verdict.blocker = nullptr;
    verdict.choices.clear();
    return true;
}
} // namespace effectsupport
