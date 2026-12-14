// S4-3: EnterPlan & EnterBatch CR 616.1a-g evaluation and replacement execution (see server_enter_event.h).

#include "server_enter_event.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_support.h"
#include "effects/replacement_order.h"
#include "server_card.h"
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

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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
                        const QSet<const Server_Card *> &entering)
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
                if (spec.entersTappedValid.matches(serverrules::factsOf(library, card, controller == holderPlayer,
                                                                        card == holder)) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

bool entersUntappedByLine(const rules::CardScriptLibrary &library,
                          const QList<Server_Player *> &live,
                          const Server_Card *card,
                          const Server_Player *controller,
                          const QSet<const Server_Card *> &entering,
                          bool &unreadable)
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
                const rules::Match m = spec.entersTappedValid.matches(
                    serverrules::factsOf(library, card, controller == holderPlayer, card == holder));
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
                             const QSet<const Server_Card *> &enteringSet)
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
                const int life = p->getLifeTotal();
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
                     int delta)
{
    if (delta <= 0) {
        return;
    }
    const int before = card->getCounter(card->counterIdForType(counterType));
    mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType, before + delta);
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
                                     GameEventStorage &ges)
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
            addCounterDelta(ges, controller, table, card, QStringLiteral("loyalty"), landing);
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
                    addCounterDelta(ges, controller, table, card, counterType, amount);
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
                addCounterDelta(ges, controller, table, card, spec.enterTapped.counterType, amount);
            }
        }
    }

    if (plan.doesntUntap && !card->getDoesntUntap()) {
        controller->setCardAttrHelper(ges, playerId, table->getName(), card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
    }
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
