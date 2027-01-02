// Phases: the resolve side (PHASING). The support side is libcockatrice/rules/effects/phases.cpp.
// The same family resolves `EndTurn` (CR 723): every other spell on the stack is exiled, then the turn ends at once
// (Server_Game::endTurnToCleanup), skipping the end step. Abilities on the stack (triggers and activated abilities) are
// moved off the stack with the spells (effectsupport::moveCards); being tokens, they cease to exist rather than
// land in exile, and no longer count toward ActivationLimit$. A turn can't be taken back, so the resolve can't be
// undone. Phases out the targets or the Defined$ permanents (Self, Targeted, Enchanted, Valid <selector>...). The cards
// attached to them phase out with them; they all phase in at their controller's next untap step
// (TurnService::phaseInActivePlayer). Nothing leaves the battlefield.
// `AnyNumber$ True` asks the caster which of the Defined$ cards phase out (none up to all of them).
// `WontPhaseInNormal$ True` holds what phases out: the untap step leaves it (Server_Card::getPhasedOutHeld).
// `Defined$ Remembered | PhaseInOrOut$ True` phases the remembered cards in (tapped with `Tapped$ True`) or out.
// `PhaseInOrOut$ True` with `AllValid$` is the simultaneous swap: both groups are picked from the board as the link
// finds it, so a creature that phases in is not phased out again by the same effect.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support_card_snapshot.h"
#include "../effect_support_utils.h"
#include "../server_cant_actions.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_phasing.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_rules_support.h"
#include "../server_turn_service.h"

#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_reverse_turn.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_specs/phases_link_spec.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Phases");
/// A mass phase-out larger than this is refused whole: half a board left for the wrath is worse than none.
constexpr int kMassCap = 200;
/// Most cards one "any number of them" question lists.
constexpr int kMaxOptions = 150;

/// One cardId:playerId:indirect entry per card whose flag the effect set.
QString entry(const Server_Card *card, int playerId)
{
    return QStringLiteral("%1:%2:%3").arg(playerId).arg(card->getId()).arg(card->getPhasedOutIndirectly() ? 1 : 0);
}

void sendTapped(GameEventStorage &ges, Server_Card *card, int playerId, bool tapped)
{
    card->setTapped(tapped);
    Event_SetCardAttr event;
    event.set_zone_name(std::string("table"));
    event.set_card_id(card->getId());
    event.set_attribute(AttrTapped);
    event.set_attr_value(tapped ? "1" : "0");
    ges.enqueueGameEvent(event, playerId);
}

class PhasesEffect : public PlannedEffect
{
public:
    PhasesEffect(Server_Game *_game,
                 QList<EffectTarget> _subjects,
                 QList<EffectTarget> _returning = {},
                 bool _hold = false,
                 bool _returnTapped = false)
        : game(_game), subjects(std::move(_subjects)), returning(std::move(_returning)), hold(_hold),
          returnTapped(_returnTapped)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        QSet<Server_Card *> direct;
        for (const EffectTarget &each : subjects) {
            if (each.card && serverrules::exists(each.card)) {
                direct.insert(each.card);
            }
        }
        ResolveUndoStep undoStep = effecthandlers::handlerStep(kFamily, -1, -1);
        const bool combatActive = game->getCombat().isActive();
        std::shared_ptr<CombatState> combatBefore;
        if (combatActive) {
            combatBefore = std::make_shared<CombatState>(game->getCombat());
        }
        QStringList changedEntries;
        QStringList wasAttacking;
        QList<Server_Card *> all;
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller) {
                continue;
            }
            // A `Mode$ CantPhaseOut` static keeps the card phased in.
            if (!serverrules::canPhaseOut(each.card)) {
                continue;
            }
            const QList<Server_Card *> phased = phasing::phaseOut(ges, each.card, direct);
            if (hold && !phased.isEmpty()) {
                each.card->setPhasedOutHeld(true); // its attachments phase in with it
            }
            for (Server_Card *card : phased) {
                const int ownerId = card->getZone() && card->getZone()->getPlayer()
                                        ? card->getZone()->getPlayer()->getPlayerId()
                                        : each.controller->getPlayerId();
                changedEntries.append(entry(card, ownerId));
                if (card->getAttacking()) {
                    wasAttacking.append(QStringLiteral("%1:%2").arg(ownerId).arg(card->getId()));
                }
                all.append(card);
                if (combatActive) {
                    combat::cardLeft(game, ges, ownerId, card->getId());
                }
            }
        }
        QStringList returnedEntries;
        QStringList tappedEntries;
        QVariantMap returnedFaces;
        QList<Server_Card *> returned;
        const auto recordFacesBefore = [](auto &&self, const Server_Card *card,
                                          QMap<const Server_Card *, QString> &faces) -> void {
            faces.insert(card, card->getActiveFace());
            for (const Server_Card *attached : card->getAttachedCards()) {
                if (attached->getPhasedOutIndirectly() && !faces.contains(attached)) {
                    self(self, attached, faces);
                }
            }
        };
        for (const EffectTarget &each : returning) {
            if (!each.card || !each.controller || !each.card->getPhasedOut()) {
                continue;
            }
            // A `Mode$ CantPhaseIn` static keeps the card phased out.
            if (!serverrules::canPhaseIn(each.card)) {
                continue;
            }
            const bool indirectly = each.card->getPhasedOutIndirectly();
            const bool held = each.card->getPhasedOutHeld();
            QMap<const Server_Card *, QString> facesBefore;
            recordFacesBefore(recordFacesBefore, each.card, facesBefore);
            for (Server_Card *card : phasing::phaseIn(ges, each.card)) {
                const Server_CardZone *zone = card->getZone();
                const int holderId =
                    zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : each.controller->getPlayerId();
                returnedEntries.append(QStringLiteral("%1:%2:%3:%4")
                                           .arg(holderId)
                                           .arg(card->getId())
                                           .arg(card != each.card || indirectly ? 1 : 0)
                                           .arg(card == each.card && held ? 1 : 0));
                if (const auto it = facesBefore.constFind(card);
                    it != facesBefore.constEnd() && it.value() != card->getActiveFace()) {
                    returnedFaces.insert(QStringLiteral("%1:%2").arg(holderId).arg(card->getId()), it.value());
                }
                returned.append(card);
                // CR 701.21a: an untapped permanent that phases in tapped becomes tapped, so it raises the
                // trigger event ("whenever a creature becomes tapped").
                if (returnTapped && card == each.card && !card->getTapped() && zone && zone->getPlayer() &&
                    mutators::setCardTapped(zone->getPlayer(), ges, card, true, true)) {
                    tappedEntries.append(QStringLiteral("%1:%2").arg(holderId).arg(card->getId()));
                }
            }
        }
        if (all.isEmpty() && returned.isEmpty()) {
            return; // nothing to change or undo
        }
        const int playerId = (subjects.isEmpty() ? returning : subjects).first().controller->getPlayerId();
        // Anthems may have left; counts and P/T are read from the board that exists now. An effect that held what
        // phased in here (ForgetOnPhasedIn$) ends with this recompute: the undo of this resolve brings it back too.
        const QList<EffectStatic> effectsBefore = game->getEffectStatics();
        game->recomputeStatics(ges);
        QList<ResolveUndoStep> endedSteps;
        for (int i = 0; i < effectsBefore.size(); ++i) {
            const EffectStatic &was = effectsBefore.at(i);
            if (!was.forgetOnPhasedIn) {
                continue;
            }
            const QList<EffectStatic> &now = game->getEffectStatics();
            if (std::any_of(now.cbegin(), now.cend(),
                            [&was](const EffectStatic &other) { return other.id == was.id; })) {
                continue;
            }
            const ResolveUndoStep ended = serverrules::effectEndedStep(game, was, i);
            endedSteps.append(ended);
        }
        if (!all.isEmpty()) {
            announce(ges, Event_GameLogNotice::PHASED_OUT, all, playerId);
        }
        if (!returned.isEmpty()) {
            announce(ges, Event_GameLogNotice::PHASED_IN, returned, returning.first().controller->getPlayerId());
        }
        undoStep.playerId = playerId;
        undoStep.combatBefore = combatBefore;
        undoStep.data.insert(QStringLiteral("cards"), changedEntries);
        undoStep.data.insert(QStringLiteral("wasAttacking"), wasAttacking);
        undoStep.data.insert(QStringLiteral("returned"), returnedEntries);
        undoStep.data.insert(QStringLiteral("returnedFaces"), returnedFaces);
        undoStep.data.insert(QStringLiteral("tapped"), tappedEntries);
        undoSteps.append(undoStep);
        undoSteps.append(endedSteps);
    }

private:
    static void announce(GameEventStorage &ges,
                         Event_GameLogNotice::NoticeType type,
                         const QList<Server_Card *> &cards,
                         int playerId)
    {
        Event_GameLogNotice notice = effecthandlers::makeNotice(
            type, nameOf(cards.first()), {}, static_cast<int>(cards.size()) - 1, cards.first()->getId());
        ges.enqueueGameEvent(notice, playerId);
    }

    Server_Game *game;
    QList<EffectTarget> subjects;  ///< these phase out
    QList<EffectTarget> returning; ///< these phase in
    bool hold;                     ///< what phases out stays out through the untap step
    bool returnTapped;             ///< what phases in does so tapped
};

/// Exiles the spells and abilities @p items on the stack (the resolving one is not among them: it is put away by the
/// resolve itself).
void exileStackItems(const QList<Server_Card *> &items, GameEventStorage &ges)
{
    for (Server_Card *spell : items) {
        Server_CardZone *stack = spell->getZone();
        Server_Player *owner = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
        Server_CardZone *exile = owner ? owner->getZones().value(ZoneNames::EXILE) : nullptr;
        if (exile) {
            if (spell->isOfferedAbility()) {
                spell->setActivationCounted(false); // an exiled ability no longer counts for ActivationLimit$
            }
            effectsupport::moveCards(ges, owner, stack, {spell}, exile, 0);
        }
    }
}

/// Every card on the stack but the resolving one.
QList<Server_Card *> stackItemsExcept(const EffectPlanContext &ctx)
{
    QList<Server_Card *> spells;
    for (Server_Player *player : ctx.players) {
        const Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        for (Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card != ctx.spell) {
                spells.append(card);
            }
        }
    }
    return spells;
}

/// EndTurn: exile the spells and abilities on the stack (the resolving one stays, it is put away by the resolve), then
/// end the turn.
class EndTurnEffect : public PlannedEffect
{
public:
    EndTurnEffect(Server_Game *_game, QList<Server_Card *> _items) : game(_game), items(std::move(_items))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        exileStackItems(items, ges);
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, -1, -1);
        step.data.insert(QStringLiteral("endTurn"), true);
        undoSteps.append(step);
        ges.flushToGame(game); // what the resolve did so far is told before the turn changes
        game->endTurnToCleanup();
    }

private:
    Server_Game *game;
    QList<Server_Card *> items;
};

QString planEndTurn(const EffectPlanContext &ctx, EffectPlan &out)
{
    out.effects.append(std::make_shared<EndTurnEffect>(ctx.game, stackItemsExcept(ctx)));
    return {};
}

/// EndOfTurn: arms one end-step duty per Defined$ permanent (AtEOT$ Sacrifice / Exile / Destroy), the delayed
/// trigger "at the beginning of the next end step".
class EndOfTurnEffect : public PlannedEffect
{
public:
    EndOfTurnEffect(Server_Game *_game, QList<EffectTarget> _subjects, int _action, QString _source)
        : game(_game), subjects(std::move(_subjects)), action(_action), source(std::move(_source))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller || !serverrules::exists(each.card)) {
                continue;
            }
            EndStepDuty duty;
            duty.playerId = each.controller->getPlayerId();
            duty.cardId = each.card->getId();
            duty.setCard(each.card);
            duty.action = action;
            duty.source = source;
            game->addEndStepDuty(duty);
            ResolveUndoStep step = effecthandlers::handlerStep(kFamily, duty.playerId, duty.cardId);
            step.data.insert(QStringLiteral("endStepDuty"), true);
            step.data.insert(QStringLiteral("source"), source);
            undoSteps.append(step);
        }
    }

private:
    Server_Game *game;
    QList<EffectTarget> subjects;
    int action;
    QString source;
};

QString planEndOfTurn(const EffectPlanContext &ctx, const rules::ScriptAbility &link, EffectPlan &out)
{
    const rules::PhasesLinkSpec linkSpec{link};
    const rules::TokenEffect::EndStep action = rules::TokenEffect::endStepFromName(linkSpec.atEOT());
    if (action == rules::TokenEffect::EndStep::None) {
        return QStringLiteral("EndOfTurn has an AtEOT$ the server does not run; resolve it by hand");
    }
    if (linkSpec.hasConditionActivationLimit()) {
        // This turn's activations of the ability that reached the link, this one included (counted at activation).
        rules::ConditionCompare compare;
        int index = ctx.spell ? ctx.spell->getOfferedAbility() : -1;
        if (index < 0 && ctx.spell) {
            index = ctx.spell->getRiderActivationIndex(); // a mana ability's rider token
        }
        Server_Card *activated = ctx.spell ? ctx.spell->getOfferedTriggerSource() : nullptr;
        if (!rules::ConditionCompare::parse(linkSpec.conditionActivationLimit().trimmed(), compare) ||
            !compare.operandSVar.isEmpty() || compare.op == rules::ConditionCompare::Mod || index < 0 || !activated) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("ConditionActivationLimit:no-activation"), QStringLiteral("resolve"));
            return QStringLiteral("EndOfTurn counts activations of an ability that was not activated here; resolve it "
                                  "by hand");
        }
        if (!compare.test(activated->getActivationCount(index, ctx.game->getTurnEpoch()), compare.value)) {
            return {}; // the condition failed: the link does nothing
        }
    }
    QList<EffectTarget> subjects;
    const QString defined = linkSpec.defined().trimmed();
    if (const QString reason = definedresolver::resolveCards(
            rules::DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined), ctx, ZoneNames::TABLE,
            subjects);
        !reason.isEmpty()) {
        return reason;
    }
    QList<EffectTarget> kept;
    for (const EffectTarget &each : subjects) {
        if (each.card && each.controller && serverrules::exists(each.card)) {
            kept.append(each);
        }
    }
    if (!kept.isEmpty()) {
        const QString source = ctx.spell             ? nameOf(ctx.spell)
                               : ctx.sourcePermanent ? nameOf(ctx.sourcePermanent)
                                                     : QString();
        out.effects.append(std::make_shared<EndOfTurnEffect>(ctx.game, kept, int(action), source));
    }
    return {};
}

/// EndCombatPhase: exile the stack (CR 723-like: every other spell and ability), then leave combat for the
/// postcombat main. Ending the phase can't be taken back.
class EndCombatPhaseEffect : public PlannedEffect
{
public:
    EndCombatPhaseEffect(Server_Game *_game, QList<Server_Card *> _items) : game(_game), items(std::move(_items))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        exileStackItems(items, ges);
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, -1, -1);
        step.data.insert(QStringLiteral("endCombat"), true);
        undoSteps.append(step);
        ges.flushToGame(game);
        const int phase = game->turn().getActivePhase();
        if (phase >= combat::FIRST_PHASE && phase <= combat::LAST_PHASE) {
            game->turn().setActivePhase(9); // the postcombat main: the combat phase is over
        }
    }

private:
    Server_Game *game;
    QList<Server_Card *> items;
};

QString planEndCombatPhase(const EffectPlanContext &ctx, const rules::ScriptAbility &link, EffectPlan &out)
{
    const rules::PhasesLinkSpec linkSpec{link};
    if (linkSpec.hasConditionPhases()) {
        QList<int> phases;
        if (!rules::LinkGate::parsePhases(linkSpec.conditionPhases(), &phases)) {
            return QStringLiteral("EndCombatPhase has a ConditionPhases$ the server does not know; resolve it by hand");
        }
        if (!phases.contains(ctx.game->turn().getActivePhase())) {
            return {}; // the condition failed: the link does nothing, like any other Condition*
        }
    }
    out.effects.append(std::make_shared<EndCombatPhaseEffect>(ctx.game, stackItemsExcept(ctx)));
    return {};
}

/// ReverseTurnOrder: the turn order toggle the manual command also uses.
class ReverseTurnOrderEffect : public PlannedEffect
{
public:
    ReverseTurnOrderEffect(Server_Game *_game, int _playerId) : game(_game), playerId(_playerId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const bool reversed = game->reverseTurnOrder();
        sendOrder(ges, reversed);
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, playerId, -1);
        step.data.insert(QStringLiteral("reverseTurn"), reversed);
        undoSteps.append(step);
    }

    void sendOrder(GameEventStorage &ges, bool reversed)
    {
        Event_ReverseTurn event;
        event.set_reversed(reversed);
        ges.enqueueGameEvent(event, playerId);
    }

private:
    Server_Game *game;
    int playerId;
};

Server_Card *findCard(Server_Game *game, int playerId, int cardId)
{
    Server_Player *p = findLivePlayer(game, playerId);
    if (!p) {
        return nullptr;
    }
    // PHASING: undo/checkUndo of a phase step must find the phased-out cards themselves, so it reads the raw table.
    for (Server_Card *card : serverrules::tableCardsOf(p)) {
        if (card->getId() == cardId) {
            return card;
        }
    }
    return nullptr;
}

/// "Each creature target player controls": the creatures on the target player's battlefield.
QString planTargetPlayer(const EffectPlanContext &ctx, QList<EffectTarget> &subjects)
{
    if (!ctx.targeted || !ctx.targetPlayer || !ctx.library) {
        return QStringLiteral("the target player is not known; phase the creatures out by hand");
    }
    const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
    for (Server_Card *card : serverrules::permanentsOf(ctx.targetPlayer)) {
        const rules::Match match =
            creature.matches(serverrules::factsOf(*ctx.library, card, ctx.targetPlayer == ctx.caster));
        if (match == rules::Match::Unknown) {
            return QStringLiteral("can't tell whether %1 is a creature; resolve it by hand").arg(nameOf(card));
        }
        if (match == rules::Match::Yes) {
            subjects.append({nullptr, card, ctx.targetPlayer});
        }
    }
    return {};
}

/// "All nontoken artifacts phase out": every permanent on any battlefield that matches the link's AllValid$ selector.
/// A card the selector can't be judged on refuses the whole link, so nothing is half phased out.
QString planMass(const EffectPlanContext &ctx, const QString &selectorText, QList<EffectTarget> &subjects)
{
    if (!ctx.library) {
        return QStringLiteral("no card scripts; resolve it by hand");
    }
    const rules::ValidSelector selector = rules::ValidSelector::parse(selectorText);
    if (!selector.isSupported()) {
        return QStringLiteral("the AllValid$ selector is not one the server can read; resolve it by hand");
    }
    for (Server_Player *player : ctx.players) {
        for (Server_Card *card : serverrules::permanentsOf(player)) {
            // `Other` leaves out the resolving source; `IsRemembered` reads what earlier links remembered.
            rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, player == ctx.caster,
                                                          ctx.sourcePermanent && card == ctx.sourcePermanent);
            facts.rememberedKnown = ctx.remembered && ctx.remembered->produced;
            facts.isRemembered = ctx.remembered && ctx.remembered->cards.contains(card);
            const rules::Match match = selector.matches(facts);
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 matches %2; resolve it by hand")
                    .arg(nameOf(card), selectorText);
            }
            if (match == rules::Match::Yes) {
                subjects.append({nullptr, card, player});
            }
        }
    }
    if (subjects.size() > kMassCap) {
        subjects.clear();
        return QStringLiteral("too many permanents to phase out at once; resolve it by hand");
    }
    return {};
}

/// "All phased-out creatures phase in and all creatures with phasing phase out". A creature that phased out indirectly
/// phases in with its host, never by itself (CR 702.26g).
QString planSwap(const EffectPlanContext &ctx, QList<EffectTarget> &leaving, QList<EffectTarget> &returning)
{
    if (!ctx.library) {
        return QStringLiteral("no card scripts; resolve it by hand");
    }
    const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
    for (Server_Player *player : ctx.players) {
        // PHASING: the swap must see phased-out creatures to phase them in, so it walks the raw table on purpose.
        for (Server_Card *card : serverrules::tableCardsOf(player)) {
            const rules::Match match = creature.matches(serverrules::factsOf(*ctx.library, card, player == ctx.caster));
            if (match == rules::Match::Unknown) {
                return QStringLiteral("can't tell whether %1 is a creature; resolve it by hand").arg(nameOf(card));
            }
            if (match != rules::Match::Yes) {
                continue;
            }
            if (card->getPhasedOut()) {
                const Server_Card *host = card->getPhasedOutIndirectly() ? card->getParentCard() : nullptr;
                if ((!host || !host->getPhasedOut()) && serverrules::canPhaseIn(card)) {
                    returning.append({nullptr, card, player});
                }
                continue;
            }
            bool unknown = false;
            if (combatKeywordsOf(*ctx.library, card, &unknown).contains(QStringLiteral("Phasing"))) {
                if (serverrules::canPhaseOut(card)) {
                    leaving.append({nullptr, card, player});
                }
            } else if (unknown) {
                return QStringLiteral("can't tell whether %1 has phasing; resolve it by hand").arg(nameOf(card));
            }
        }
    }
    return {};
}

class PhasesHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Phases"), QStringLiteral("EndTurn"), QStringLiteral("EndOfTurn"),
                QStringLiteral("EndCombatPhase"), QStringLiteral("ReverseTurnOrder")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("EndTurn")) {
            return planEndTurn(ctx, out);
        }
        if (link.api == QLatin1String("EndOfTurn")) {
            return planEndOfTurn(ctx, link, out);
        }
        if (link.api == QLatin1String("EndCombatPhase")) {
            return planEndCombatPhase(ctx, link, out);
        }
        if (link.api == QLatin1String("ReverseTurnOrder")) {
            out.effects.append(std::make_shared<ReverseTurnOrderEffect>(ctx.game, ctx.caster->getPlayerId()));
            return {};
        }
        QList<EffectTarget> subjects;
        QList<EffectTarget> returning;
        if (rules::PhasesLinkSpec(link).hasAllValid()) {
            const bool massBySelector = !rules::PhasesLinkSpec(link).hasPhaseInOrOut() &&
                                        !rules::PhasesLinkSpec(link).hasValidTgts() &&
                                        !rules::PhasesLinkSpec(link).hasDefined();
            const QString reason = rules::PhasesLinkSpec(link).hasPhaseInOrOut() ? planSwap(ctx, subjects, returning)
                                   : massBySelector
                                       ? planMass(ctx, rules::PhasesLinkSpec(link).allValid().trimmed(), subjects)
                                       : planTargetPlayer(ctx, subjects);
            if (!reason.isEmpty()) {
                return reason;
            }
        } else if (!rules::PhasesLinkSpec(link).hasValidTgts()) {
            const QString defined = rules::PhasesLinkSpec(link).defined().trimmed();
            // PHASING: phasing itself must see phased-out permanents (to phase them in), so it asks the Defined reader
            // for the raw battlefield including them; everything else goes through the existence gate.
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined), ctx,
                    ZoneNames::TABLE, subjects, /*includePhasedOut=*/true);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            if (!ctx.targeted) {
                return QStringLiteral("Phases is not resolved by the server yet");
            }
            if (ctx.targets.isEmpty()) {
                if (ctx.targetCard) {
                    EffectTarget one;
                    one.card = ctx.targetCard;
                    one.controller = ctx.targetController;
                    subjects.append(one);
                }
            } else {
                for (const EffectTarget &each : ctx.targets) {
                    if (!each.card) {
                        return QStringLiteral("this spell targets a card, not a player");
                    }
                    subjects.append(each);
                }
            }
            // `Defined$ Self & Targeted` (U.S.S. Defiant): the parts beside the link's own targets.
            QList<EffectTarget> besides;
            if (const QString reason = definedresolver::resolvePartsBesideTargets(link, ctx, ZoneNames::TABLE, besides);
                !reason.isEmpty()) {
                return reason;
            }
            for (const EffectTarget &each : besides) {
                if (std::none_of(subjects.cbegin(), subjects.cend(),
                                 [&each](const EffectTarget &have) { return have.card == each.card; })) {
                    subjects.append(each);
                }
            }
        }
        // `Defined$ Remembered | PhaseInOrOut$ True`: the phased-out ones phase in (an attachment with its host).
        if (rules::PhasesLinkSpec(link).hasPhaseInOrOut() && !rules::PhasesLinkSpec(link).hasAllValid()) {
            const QList<EffectTarget> named = subjects;
            subjects.clear();
            for (const EffectTarget &each : named) {
                if (!each.card || !each.card->getPhasedOut()) {
                    subjects.append(each);
                    continue;
                }
                const Server_Card *host = each.card->getPhasedOutIndirectly() ? each.card->getParentCard() : nullptr;
                if (!host || !host->getPhasedOut()) {
                    returning.append(each);
                }
            }
        }
        QList<EffectTarget> kept;
        QList<EffectTarget> live;
        effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Skip, QString(), live);
        for (const EffectTarget &each : live) {
            if (!each.card || !serverrules::exists(each.card)) {
                continue; // phased out already, or leaving: there is nothing to phase out
            }
            kept.append(each);
        }
        if (kept.size() + returning.size() > kMassCap) {
            return QStringLiteral("too many permanents to phase out at once (%1); do it by hand")
                .arg(kept.size() + returning.size());
        }
        if (rules::PhasesLinkSpec(link).hasAnyNumber() && !kept.isEmpty()) {
            if (kept.size() > kMaxOptions) {
                return QStringLiteral("too many permanents to choose from; phase them out by hand");
            }
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 0;
            prompt.max = static_cast<int>(kept.size());
            prompt.text = QStringLiteral("Choose any number of permanents to phase out");
            QMap<QString, EffectTarget> byKey;
            for (const EffectTarget &each : kept) {
                PromptOption o;
                o.key = QStringLiteral("c%1:%2").arg(each.controller->getPlayerId()).arg(each.card->getId());
                o.label = nameOf(each.card);
                o.playerId = each.controller->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = each.card->getId();
                prompt.options.append(o);
                byKey.insert(o.key, each);
            }
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            kept.clear();
            for (const QString &key : keys) {
                kept.append(byKey.value(key));
            }
        }
        // RememberAffected / RememberValids: the permanents this link phases out (or in, for the swap), for the
        // later links of the resolve (`Defined$ Remembered`). Collected once nothing can refuse any more.
        const auto flag = [&link](const char *key) { return link.flag(QString::fromLatin1(key)); };
        if ((flag("RememberAffected") || flag("RememberValids")) && ctx.remembered) {
            for (const QList<EffectTarget> *list : {&kept, &returning}) {
                for (const EffectTarget &each : *list) {
                    if (each.card && !ctx.remembered->cards.contains(each.card)) {
                        ctx.remembered->cards.append(each.card);
                    }
                }
            }
            ctx.remembered->produced = true;
        }
        if (!kept.isEmpty() || !returning.isEmpty()) {
            out.effects.append(
                std::make_shared<PhasesEffect>(ctx.game, kept, returning, flag("WontPhaseInNormal"), flag("Tapped")));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.contains(QStringLiteral("endTurn"))) {
            return QStringLiteral("the turn has ended and can't be taken back");
        }
        if (step.data.contains(QStringLiteral("endCombat"))) {
            return QStringLiteral("the combat phase has ended and can't be taken back");
        }
        if (step.data.contains(QStringLiteral("endStepDuty"))) {
            // The duty is gone once the end step ran: the permanent was sacrificed, exiled or destroyed by then.
            for (const EndStepDuty &duty : game->getEndStepDuties()) {
                if (duty.playerId == step.playerId && duty.cardId == step.cardId &&
                    duty.source == step.data.value(QStringLiteral("source")).toString()) {
                    return {};
                }
            }
            return QStringLiteral("the end step has already dealt with it");
        }
        for (const QString &item : step.data.value(QStringLiteral("cards")).toStringList()) {
            const QStringList parts = item.split(QLatin1Char(':'));
            const Server_Card *card = findCard(game, parts.value(0).toInt(), parts.value(1).toInt());
            if (!card) {
                return QStringLiteral("a permanent that phased out is no longer on the battlefield");
            }
            if (!card->getPhasedOut()) {
                return QStringLiteral("%1 has phased in or been changed by hand since the resolve").arg(nameOf(card));
            }
        }
        for (const QString &item : step.data.value(QStringLiteral("returned")).toStringList()) {
            const QStringList parts = item.split(QLatin1Char(':'));
            const Server_Card *card = findCard(game, parts.value(0).toInt(), parts.value(1).toInt());
            if (!card) {
                return QStringLiteral("a permanent that phased in is no longer on the battlefield");
            }
            if (card->getPhasedOut()) {
                return QStringLiteral("%1 has phased out again since the resolve").arg(nameOf(card));
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.contains(QStringLiteral("reverseTurn"))) {
            const bool reversed = game->reverseTurnOrder();
            Event_ReverseTurn event;
            event.set_reversed(reversed);
            ges.enqueueGameEvent(event, step.playerId);
            return;
        }
        if (step.data.contains(QStringLiteral("endStepDuty"))) {
            game->removeEndStepDuty(step.playerId, step.cardId, step.data.value(QStringLiteral("source")).toString());
            return;
        }
        const auto restore = [&](const char *key, bool phasedOut) {
            for (const QString &item : step.data.value(QLatin1String(key)).toStringList()) {
                const QStringList parts = item.split(QLatin1Char(':'));
                if (Server_Card *card = findCard(game, parts.value(0).toInt(), parts.value(1).toInt())) {
                    card->setPhasedOut(phasedOut, phasedOut && parts.value(2) == QLatin1String("1"));
                    card->setPhasedOutHeld(phasedOut && parts.value(3) == QLatin1String("1"));
                    Event_SetCardAttr event;
                    event.set_zone_name(std::string("table"));
                    event.set_card_id(card->getId());
                    event.set_attribute(AttrPhasedOut);
                    event.set_attr_value(phasedOut ? "1" : "0");
                    ges.enqueueGameEvent(event, parts.value(0).toInt());
                }
            }
        };
        // Restore any face change caused by showDayNightBoundFaces during phase-in (#4649) before re-phasing out.
        // Calling setCardAttrHelper directly keeps now.rules matching before.rules for delta reconcile (and emits
        // AttrActiveFace to clients).
        const QVariantMap returnedFaces = step.data.value(QStringLiteral("returnedFaces")).toMap();
        for (auto it = returnedFaces.constBegin(); it != returnedFaces.constEnd(); ++it) {
            const QStringList parts = it.key().split(QLatin1Char(':'));
            const int ownerId = parts.value(0).toInt();
            const int cardId = parts.value(1).toInt();
            Server_Player *p = findLivePlayer(game, ownerId);
            if (p && findCard(game, ownerId, cardId)) {
                const QString face = it.value().toString();
                p->setCardAttrHelper(ges, ownerId, ZoneNames::TABLE, cardId, AttrActiveFace,
                                     face.isEmpty() ? QStringLiteral("") : face);
            }
        }
        restore("cards", false);
        restore("returned", true);
        for (const QString &item : step.data.value(QStringLiteral("tapped")).toStringList()) {
            const QStringList parts = item.split(QLatin1Char(':'));
            if (Server_Card *card = findCard(game, parts.value(0).toInt(), parts.value(1).toInt())) {
                sendTapped(ges, card, parts.value(0).toInt(), false);
            }
        }
        if (step.combatBefore) {
            game->getCombat() = *step.combatBefore;
            for (const QString &item : step.data.value(QStringLiteral("wasAttacking")).toStringList()) {
                const QStringList parts = item.split(QLatin1Char(':'));
                Server_Player *p = findLivePlayer(game, parts.value(0).toInt());
                const Server_Card *card = findCard(game, parts.value(0).toInt(), parts.value(1).toInt());
                if (p && card && !card->getAttacking()) {
                    p->setCardAttrHelper(ges, p->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrAttacking,
                                         QStringLiteral("1"));
                }
            }
            combat::sendChanged(game, ges);
        }
        game->recomputeStatics(ges);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePhasesHandler()
{
    return std::make_shared<PhasesHandler>();
}
