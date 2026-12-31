// DAMAGE-PARAMS: `ReplaceDyingDefined$` on DealDamage and DamageAll ("If that creature would die this turn, exile it
// instead"). The server-side state is an EndOfTurnBuff::exileIfDies on the card, added by an ordinary Pump step (so
// undo removes it), kept in the game with the other until-end-of-turn buffs (server-only, so a reconnect needs nothing
// and the turn's end, or the card leaving the battlefield, drops it). effectsupport::moveVerdict reads it for every
// later death. Deaths inside this same resolve are planned before the buff exists, so planDyingExile also remembers the
// creatures in PlanArmContext::dyingExile and the lethal-damage pass sends those to exile through leaveOrExile.
#include "../defined_resolver.h"
#include "../effect_support_board_eval.h"
#include "../effect_support_damage.h"
#include "../effect_support_identity.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"
#include "damage_planner.h"
#include "earlier_targets.h"
#include "resolve_arms.h"
#include "resolve_internal.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/valid_selector.h>

namespace resolvearms
{

bool resolveDamageDefinedCards(const PlanArmContext &arm,
                               const QString &defined,
                               QList<EffectTarget> &out,
                               QString &reason)
{
    // DAMAGE-DEFINED: the card-valued Defined$ forms (DEFINED-S1) DealDamage reads besides Targeted and
    // TriggeredTarget, which the resolver keeps handling itself (allTargets / triggeredTargetPermanent).
    // script_support.cpp keeps the chain manual for every other DefinedSpec::Kind, so false here always means "ask
    // damagePlayers instead".
    const rules::DefinedSpec spec = rules::DefinedSpec::parse(defined);
    using Kind = rules::DefinedSpec::Kind;
    if (!spec.usesParentTarget() && spec.kind != Kind::Self && spec.kind != Kind::Enchanted &&
        spec.kind != Kind::Equipped && spec.kind != Kind::Remembered && spec.kind != Kind::ChosenCard &&
        spec.kind != Kind::ValidCards && spec.kind != Kind::Triggered && spec.kind != Kind::TriggeredAttacker &&
        spec.kind != Kind::TriggeredBlocker) {
        return false;
    }
    reason = definedresolver::resolveCards(spec, arm.handlerContext, ZoneNames::TABLE, out);
    return true;
}

QString planDamageSource(PlanArmContext &arm,
                         const DamageSourceInput &in,
                         const rules::ScriptAbility &link,
                         DamageSourcePlan &plan)
{
    // DAMAGE-SOURCE: who deals this link's damage. The plan starts as the ability's own source; a named source
    // replaces it. Anything that can't be read is a refusal (returned); a source that is gone sets plan.skipLink.
    plan.source = in.defaultSource;
    plan.controllerId = in.defaultController;
    const bool relativeSources = link.param(QStringLiteral("RelativeTarget")).trimmed() == QLatin1String("True");
    // ThisTargetedCard is Forge's word for the link's own Targeted card.
    if (const QString from = link.param(QStringLiteral("DamageSource")).trimmed() == QLatin1String("ThisTargetedCard")
                                 ? QStringLiteral("Targeted")
                                 : link.param(QStringLiteral("DamageSource")).trimmed();
        from == QLatin1String("TriggeredCardLKICopy") && arm.card->isOfferedTrigger() &&
        arm.card->getOfferedEvent().departedCard) {
        // T8-914: the creature that died (a Dies trigger) deals the damage as the object it last was. It sits
        // in a graveyard now, still the same object (the offer drops it once it moved again); its last-known
        // keywords decide lifelink / deathtouch / infect / wither, applied by the damage planner.
        const DepartedEventCard &gone = *arm.card->getOfferedEvent().departedCard;
        Server_Card *dead = arm.card->getOfferedEvent().newCardPtr();
        Server_CardZone *deadZone = dead ? dead->getZone() : nullptr;
        auto *deadController = static_cast<Server_Player *>(nullptr);
        for (Server_Player *p : arm.players) {
            if (p->getPlayerId() == gone.controllerId) {
                deadController = p;
            }
        }
        if (!dead || !deadZone || deadZone->getName() != QLatin1String(ZoneNames::GRAVE) || !deadController ||
            !gone.facts.keywordsKnown) {
            return QStringLiteral("the creature that died can't be identified; deal the damage by hand");
        }
        plan.eventSourceNamed = true;
        plan.source = dead;
        plan.controllerId = deadController->getPlayerId();
        plan.namedSource = dead;
        plan.namedLastKnown = &gone.facts;
        plan.namedSourceMine = deadController == arm.caster;
    } else if (const QString from2 = from;
               from2 == QLatin1String("TriggeredCard") || from2 == QLatin1String("TriggeredCardLKICopy")) {
        Server_Card *entered = arm.handlerContext.triggeredCard;
        Server_CardZone *enteredZone = entered ? entered->getZone() : nullptr;
        auto *enteredController = enteredZone ? qobject_cast<Server_Player *>(enteredZone->getPlayer()) : nullptr;
        if (!enteredController || enteredZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            !serverrules::exists(entered)) {
            return QStringLiteral("the permanent that entered is no longer on a battlefield; deal the damage by hand");
        }
        plan.eventSourceNamed = true;
        plan.source = entered;
        plan.controllerId = enteredController->getPlayerId();
        plan.namedSource = entered;
        plan.namedSourceMine = enteredController == arm.caster;
    } else if (from == QLatin1String("Targeted") || from == QLatin1String("ParentTarget")) {
        // TARGET-DAMAGE-SOURCE: a card an earlier targeted link chose deals the damage. Its own keywords,
        // protection and prevention apply, not the spell's. A source that is no longer a legal target
        // deals no damage (608.2b), and the rest of the spell still happens. A Targeted link with its own
        // arrows and no earlier targeted link names its own target (a creature damaging itself).
        if ((from == QLatin1String("Targeted") && in.targeted && (!in.parentTargets.isEmpty() || in.skippedBefore)) ||
            (from == QLatin1String("ParentTarget") && in.skippedBefore)) {
            return QStringLiteral("damage from %1 is not read by the server here; resolve it by hand").arg(from);
        }
        const QList<Target> &sourceSet = from == QLatin1String("Targeted") ? arm.allTargets : in.parentTargets;
        if (sourceSet.isEmpty()) {
            ++arm.supportedEffects;
            plan.skipLink = true;
            return {};
        }
        Server_Card *chosen = sourceSet.size() == 1 ? sourceSet.first().card : nullptr;
        Server_CardZone *chosenZone = chosen ? chosen->getZone() : nullptr;
        auto *chosenController = chosenZone ? qobject_cast<Server_Player *>(chosenZone->getPlayer()) : nullptr;
        if (!chosen || !chosenController || chosenZone->getName() != QLatin1String(ZoneNames::TABLE)) {
            return QStringLiteral("the damage source must be one permanent on a battlefield; deal the damage by hand");
        }
        if (!serverrules::exists(chosen) || in.leaving.contains(chosen)) {
            ++arm.supportedEffects;
            plan.skipLink = true;
            return {}; // phased out or gone before the damage: nothing deals it
        }
        plan.eventSourceNamed = true;
        plan.source = chosen;
        plan.controllerId = chosenController->getPlayerId();
        plan.namedSource = chosen;
        plan.namedSourceMine = chosenController == arm.caster;
    } else if (from == QLatin1String("Remembered")) {
        // REMEMBERED-DAMAGE-SOURCE: the one permanent an earlier link of this resolve remembered deals the
        // damage. Anything else (none, several, off the battlefield) is dealt by hand.
        Server_Card *rememberedSource = arm.remembered.cards.size() == 1 ? arm.remembered.cards.first() : nullptr;
        Server_CardZone *rememberedZone = rememberedSource ? rememberedSource->getZone() : nullptr;
        auto *rememberedController =
            rememberedZone ? qobject_cast<Server_Player *>(rememberedZone->getPlayer()) : nullptr;
        if (!rememberedController || rememberedZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            !serverrules::exists(rememberedSource)) {
            return QStringLiteral("the remembered damage source is not one permanent on a battlefield; "
                                  "deal the damage by hand");
        }
        // An earlier handler step changes the source after this plan reads its power, so a computed amount
        // would come out short. A plain number is unaffected.
        bool literal = false;
        link.param(QStringLiteral("NumDmg")).trimmed().toInt(&literal);
        if (!literal && std::any_of(arm.steps.cbegin(), arm.steps.cend(),
                                    [](const Step &earlier) { return earlier.kind == Step::Handler; })) {
            return QStringLiteral("an earlier step changes the damage source before this damage is "
                                  "counted; deal the damage by hand");
        }
        if (in.leaving.contains(rememberedSource)) {
            return QStringLiteral("the remembered damage source leaves before the damage; deal it by hand");
        }
        plan.eventSourceNamed = true;
        plan.source = rememberedSource;
        plan.controllerId = rememberedController->getPlayerId();
        plan.namedSource = rememberedSource;
        plan.namedSourceMine = rememberedController == arm.caster;
    } else if (const rules::DefinedSpec spec = rules::DefinedSpec::parse(from);
               spec.kind == rules::DefinedSpec::Enchanted || spec.kind == rules::DefinedSpec::Equipped ||
               spec.kind == rules::DefinedSpec::TriggeredTarget || spec.kind == rules::DefinedSpec::TriggeredAttacker ||
               spec.kind == rules::DefinedSpec::TriggeredSource || spec.kind == rules::DefinedSpec::ChosenCard ||
               spec.kind == rules::DefinedSpec::Imprinted) {
        // The attached-to permanent, or the damaged or attacking creature of the trigger. One that can't be
        // identified now (unattached, moved, phased out) leaves the damage to the players.
        QList<EffectTarget> named;
        if (const QString unread =
                definedresolver::resolveCards(spec, arm.handlerContext, QLatin1String(ZoneNames::TABLE), named);
            !unread.isEmpty()) {
            return unread;
        }
        if (named.size() != 1 || !serverrules::exists(named.first().card)) {
            return QStringLiteral("the damage source can't be identified; deal the damage by hand");
        }
        // An earlier handler step (Amass onto an Army already on the board) changes the source after this
        // plan reads its power, so a computed amount would come out short. A plain number is unaffected.
        if (spec.kind == rules::DefinedSpec::ChosenCard || spec.kind == rules::DefinedSpec::Imprinted) {
            bool literal = false;
            link.param(QStringLiteral("NumDmg")).trimmed().toInt(&literal);
            const bool laterChange = std::any_of(arm.steps.cbegin(), arm.steps.cend(),
                                                 [](const Step &earlier) { return earlier.kind == Step::Handler; });
            if (!literal && laterChange) {
                return QStringLiteral("an earlier step changes the damage source before this damage is "
                                      "counted; deal the damage by hand");
            }
        }
        plan.eventSourceNamed = true;
        plan.source = named.first().card;
        plan.controllerId = named.first().controller->getPlayerId();
        plan.namedSource = named.first().card;
        plan.namedSourceMine = named.first().controller == arm.caster;
    } else if (!relativeSources && !from.isEmpty() && from != QLatin1String("Self") &&
               from != QLatin1String("EffectSource") && from != QLatin1String("OriginalHost")) {
        return QStringLiteral("damage from %1 is not read by the server; resolve it by hand").arg(from);
    }
    return {};
}

QString planDyingExile(PlanArmContext &arm, const rules::ScriptAbility &link)
{
    const QString who = link.param(QStringLiteral("ReplaceDyingDefined")).trimmed();
    if (who.isEmpty()) {
        return {};
    }
    // ReplaceDyingCondition$ Kicked: the exile rider only applies when the spell was kicked (Scorching Lava).
    if (link.param(QStringLiteral("ReplaceDyingCondition")).trimmed() == QLatin1String("Kicked")) {
        const auto *spell = arm.handlerContext.spell;
        if (!spell || spell->getTimesKicked() < 0) {
            return QStringLiteral("ReplaceDyingCondition$ Kicked: whether the spell was kicked is unknown; resolve it "
                                  "by hand");
        }
        if (spell->getTimesKicked() == 0) {
            return {};
        }
    }
    // A `.Creature` suffix names the creatures among the targets: mark only those.
    const QString cardSet = who.section(QLatin1Char('.'), 0, 0);
    const bool creaturesOnly = who.section(QLatin1Char('.'), 1).trimmed() == QLatin1String("Creature");
    const bool remembered = cardSet == QLatin1String("Remembered");
    const bool targeted = cardSet == QLatin1String("Targeted") || cardSet == QLatin1String("ThisTargetedCard");
    if (!remembered && !targeted) {
        return QStringLiteral("ReplaceDyingDefined$ %1 is not read by the server; resolve it by hand").arg(who);
    }
    static const rules::ValidSelector creature = rules::ValidSelector::parse(QStringLiteral("Creature"));
    QList<std::pair<Server_Card *, Server_Player *>> marked;
    auto isCreature = [&](Server_Card *c) {
        return creature.matches(serverrules::factsOf(arm.library, c, false)) == rules::Match::Yes;
    };
    if (link.api == QLatin1String("DamageAll")) {
        if (!remembered) {
            return QStringLiteral("DamageAll names no targets for ReplaceDyingDefined$ %1; resolve it by hand")
                .arg(who);
        }
        for (Server_Player *p : arm.players) {
            for (Server_Card *c : serverrules::permanentsOf(p)) {
                if (arm.handlerContext.isDamaged && arm.handlerContext.isDamaged(c) && isCreature(c)) {
                    marked.append({c, p});
                }
            }
        }
    } else {
        for (const Target &each : arm.allTargets) {
            if (!each.card || !serverrules::onBattlefield(each.card) || !each.controller) {
                continue;
            }
            if (creaturesOnly && !isCreature(each.card)) {
                continue;
            }
            // Remembered holds the creatures the damage reached; Targeted holds the target whether or not it was hurt.
            if (remembered &&
                !(arm.handlerContext.isDamaged && arm.handlerContext.isDamaged(each.card) && isCreature(each.card))) {
                continue;
            }
            marked.append({each.card, each.controller});
        }
    }
    Step step{Step::Pump, {}, 0};
    for (const auto &[c, controller] : marked) {
        if (arm.dyingExile.contains(c)) {
            continue;
        }
        arm.dyingExile.insert(c);
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = c->getId();
        buff.exileIfDies = true;
        buff.sourceName = effecthandlers::sourceLabelOf(arm.card);
        step.buffs.append(buff);
    }
    if (!step.buffs.isEmpty()) {
        arm.steps.append(step);
    }
    return {};
}

void rememberDamaged(PlanArmContext &arm,
                     const rules::ScriptAbility &link,
                     const QList<Server_Card *> &damaged,
                     const QList<Server_Player *> &damagedPlayers)
{
    if (link.param(QStringLiteral("RememberDamaged")).trimmed() != QLatin1String("True")) {
        return;
    }
    arm.remembered.produced = true;
    arm.remembered.damageSkipped = false; // a damage link did run after the skipped one
    for (Server_Card *card : damaged) {
        if (!arm.remembered.cards.contains(card)) {
            arm.remembered.cards.append(card);
        }
    }
    // A damage link can hurt players too (the Minion of Leshrac's "if it dealt damage to you this way"): Forge's
    // remembered set holds them, so a later `ConditionPlayerDefined$ Remembered` names them.
    for (Server_Player *player : damagedPlayers) {
        if (!arm.remembered.players.contains(player)) {
            arm.remembered.players.append(player);
        }
    }
    if (!damagedPlayers.isEmpty()) {
        arm.remembered.playersProduced = true;
    }
}

bool triggeredTargetPermanent(const PlanArmContext &arm, const QString &defined, Target &out)
{
    if (defined != QLatin1String("TriggeredTarget") || !arm.card || !arm.card->isOfferedTrigger() ||
        arm.card->getOfferedEvent().damagedCardZoneChanges < 0) {
        return false;
    }
    // A permanent that moved since is a new object (rule 400.7): the record then names nothing.
    Server_Card *hit = arm.card->getOfferedEvent().damagedCardPtr();
    Server_CardZone *zone = hit ? hit->getZone() : nullptr;
    auto *controller = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
    if (controller && zone->getName() == QLatin1String(ZoneNames::TABLE) && serverrules::exists(hit)) {
        out.card = hit;
        out.controller = controller;
    }
    return true;
}

QString leaveOrExile(PlanArmContext &arm, Server_Card *creature, Server_Player *battlefield, Step &step)
{
    if (!arm.dyingExile.contains(creature)) {
        return arm.leave(creature, battlefield, step);
    }
    Step exiled{Step::LeaveBattlefield, {}, 0};
    exiled.destination = ZoneNames::EXILE;
    const QString reason = arm.leave(creature, battlefield, exiled);
    if (reason.isEmpty()) {
        arm.steps.append(exiled);
    }
    return reason;
}

// The DealDamage / DamageAll plan: the resolver's arm moved out as is, its locals arriving through arm and deps.
std::optional<QString> planDealDamageArm(PlanArmContext &arm,
                                         const rules::ScriptAbility &link,
                                         const QString &api,
                                         const QString &defined,
                                         bool targeted,
                                         const DealDamageDeps &deps,
                                         bool &skipLink)
{
    auto &damage = deps.damage;
    auto &handlerContext = deps.handlerContext;
    Server_Game *const game = deps.game;
    const auto &library = arm.library;
    Server_Card *const card = arm.card;
    Server_Player *const caster = arm.caster;
    Server_Card *const sourcePermanent = arm.sourcePermanent;
    const auto &players = arm.players;
    const auto &allTargets = arm.allTargets;
    const auto &definedPlayers = arm.definedPlayers;
    auto &prompts = arm.prompts;
    auto &remembered = arm.remembered;
    const auto &plannedDrawn = arm.plannedDrawn;
    auto &steps = arm.steps;
    const auto &repeatPass = deps.repeatPass;
    const auto &supportedLinks = deps.supportedLinks;
    const int linkIndex = deps.linkIndex;
    const auto &chainUse = deps.chainUse;
    const auto &libraryLedger = deps.libraryLedger;
    const auto &parentTargets = deps.parentTargets;
    const auto &skippedTargetedBefore = deps.skippedTargetedBefore;
    const auto &leaving = deps.leaving;
    auto &eventSourceNamed = damage.eventSourceNamed;
    auto &damageLinkRetired = damage.damageLinkRetired;
    auto &effectDamageSource = damage.effectDamageSource;
    auto &effectDamageSourceController = damage.effectDamageSourceController;
    auto &damagedByLink = damage.damagedByLink;
    auto &damagedPlayersByLink = damage.damagedPlayersByLink;
    auto &damageDealtByLink = damage.damageDealtByLink;
    auto &rememberAmountLink = damage.rememberAmountLink;
    auto &excessSVar = damage.excessSVar;
    auto &excessSVarCondition = damage.excessSVarCondition;
    auto &excessDamageTo = damage.excessDamageTo;
    auto &excessDamageCondition = damage.excessDamageCondition;
    auto &excessStored = damage.excessStored;
    auto &excessRedirected = damage.excessRedirected;
    auto &dealExcessToPlayer = damage.dealExcessToPlayer;
    auto &damageUnpreventable = damage.damageUnpreventable;
    auto &retiredEffects = damage.retiredEffects;
    auto &effectRefusal = damage.effectRefusal;
    const bool bodyFirst = damage.bodyFirst;
    const bool planPreventionStopped = deps.planPreventionStopped;
    bool rememberRedirectedExcess = false;
    auto linkRetired = [&damage]() { return damage.linkRetired(); };
    // Damage: creatures are marked (and, below, destroyed when it is lethal), planeswalkers and battles lose
    // their one loyalty or defense counter. Nothing in the chain moves the damaged cards before the end.
    // @p source: the permanent a link's DamageSource$ names, whose own keywords change the damage (null: the
    // spell/ability).
    // S2b: a redirect DamageBodyLine is planned by planDamageRedirectBody instead of the gate (which blocks every
    // DamageBodyLine). T8-402: an Effect-held one is planned too when it sends the damage to the remembered set or to
    // the damage source's controller (hasDamageRedirectBody reads those).
    // FX-PREVENT: damage a resolved Effect prevents is not planned; its notices go out when the steps run.
    auto damageRefusal = [&](const Server_Card *source = nullptr, bool sourceMine = true, const QString &damageApi = {},
                             const rules::CardFacts *lastKnown = nullptr) {
        return damage.damageRefusal(source, sourceMine, damageApi, lastKnown);
    };
    auto preventedByEffect = [&](Server_Player *victim, Server_Card *victimCard, int amount) {
        return damage.preventedByEffect(victim, victimCard, amount);
    };
    auto replacedByPermanents = [&](Server_Player *victim, Server_Card *victimCard, int amount, bool keepShield = false,
                                    const QList<int> *stepRetired = nullptr) {
        return damage.replacedByPermanents(victim, victimCard, amount, keepShield, stepRetired);
    };
    auto divideAmong = [&](const QList<Target> &hit, int total, const QString &what, QList<int> &split,
                           Server_Player *responder = nullptr,
                           int minEach = 1) { return damage.divideAmong(hit, total, what, split, responder, minEach); };
    // T8-543: a player's share of the damage, as poison counters for Infect (CR 120.3a) or as life loss. Every step
    // is its own undo entry.
    auto applyPlayerDamage = [&](const QList<Server_Player *> &to, int hurt) -> QString {
        return damage.applyPlayerDamage(to, hurt);
    };
    // C3a: "damage that would be dealt to you is dealt to CARDNAME instead" is applied before anything else on the
    // victim; the holder then takes it like any other damage to a permanent.
    // RX3: a once-only Effect line that sent the damage elsewhere is used up in these steps; the damage is dealt to
    // the card or player it names (what else changes it there was ruled out by damageRedirect).
    auto useUpEffect = [&](int effectId) { damage.useUpEffect(effectId); };
    auto dealRedirected = [&](const effectsupport::DamageRedirect &redirect, int amount) {
        return damage.dealRedirected(redirect, amount);
    };
    auto damageCard = [&](Server_Card *permanent, Server_Player *battlefield, int amount) {
        return damage.damageCard(permanent, battlefield, amount);
    };

    // NO-PREVENTION: `NoPrevention$ True` (the damage can't be prevented): shields and prevention lines do
    // not reduce this link's damage (CR 615.12).
    damageUnpreventable =
        planPreventionStopped || link.param(QStringLiteral("NoPrevention")).trimmed() == QLatin1String("True");
    damage.clearLifelink();
    // DAMAGE-SOURCE: the permanent that set an Entered trigger off deals the damage instead of the ability's
    // source. It is read live, so it must still be on a battlefield (a source that left would need last-known
    // information the server doesn't keep, so that stays manual).
    eventSourceNamed = false;
    effectDamageSource = card->isOfferedTrigger() ? sourcePermanent : card;
    if (card->isOfferedTrigger() && !effectDamageSource) {
        // CR 113.7a / 608.2h: the trigger's source left the battlefield while it was on the stack; the card
        // in its new zone still names the damage source for events and prevention.
        effectDamageSource = effectsupport::departedOfferedSource(card);
    }
    effectDamageSourceController = caster->getPlayerId();
    if (effectDamageSource && effectDamageSource != card) {
        Server_CardZone *zone = effectDamageSource->getZone();
        auto *ownerZonePlayer = zone && zone->getName() == ZoneNames::TABLE ? zone->getPlayer() : nullptr;
        if (ownerZonePlayer) {
            effectDamageSourceController = ownerZonePlayer->getPlayerId();
        }
    }
    resolvearms::DamageSourcePlan sourcePlan;
    {
        const resolvearms::DamageSourceInput sourceInput{
            effectDamageSource, effectDamageSourceController,        targeted,
            parentTargets,      skippedTargetedBefore.at(linkIndex), leaving};
        if (const QString unread = resolvearms::planDamageSource(arm, sourceInput, link, sourcePlan);
            !unread.isEmpty()) {
            return unread;
        }
    }
    if (sourcePlan.skipLink) {
        skipLink = true;
        return std::nullopt;
    }
    effectDamageSource = sourcePlan.source;
    effectDamageSourceController = sourcePlan.controllerId;
    eventSourceNamed = sourcePlan.eventSourceNamed;
    const Server_Card *namedSource = sourcePlan.namedSource;
    const rules::CardFacts *namedLastKnown = sourcePlan.namedLastKnown;
    const bool namedSourceMine = sourcePlan.namedSourceMine;
    // RELATIVE-SOURCES: many sources, each named below as it deals its damage.
    const bool relativeSources = link.param(QStringLiteral("RelativeTarget")).trimmed() == QLatin1String("True");
    const QString sourceRefusal = damageRefusal(namedSource, namedSourceMine, api, namedLastKnown);
    if (!sourceRefusal.isEmpty()) {
        return sourceRefusal;
    }
    damagedByLink.clear();
    damagedPlayersByLink.clear();
    damageDealtByLink = 0;
    rememberAmountLink = link.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True");
    // EXCESS-DAMAGE: this link's own excess settings (each link starts clean).
    excessSVar = link.param(QStringLiteral("ExcessSVar")).trimmed();
    excessSVarCondition = link.param(QStringLiteral("ExcessSVarCondition")).trimmed();
    excessDamageTo = link.param(QStringLiteral("ExcessDamage")).trimmed();
    excessDamageCondition = link.param(QStringLiteral("ExcessDamageCondition")).trimmed();
    rememberRedirectedExcess =
        link.param(QStringLiteral("RememberRedirectedExcess")).trimmed() == QLatin1String("True");
    excessStored = 0;
    excessRedirected = 0;
    dealExcessToPlayer = nullptr;
    damageLinkRetired = retiredEffects;
    int amount = 0;
    // T8-991: a pass's `CardsDrawn` count is read for the pass player with the draws planned so far (this
    // pass's own included) added to the turn history.
    EffectPlanContext damageAmountContext = handlerContext;
    int drawnThisPass = 0;
    if (link.param(QStringLiteral("NumDmg")).trimmed() == QLatin1String("TargetedPlayer$CardsDrawn")) {
        const auto here = repeatPass.constFind(linkIndex);
        if (here != repeatPass.constEnd()) {
            Server_Player *drawer = deps.repeatPassPlayers.value(here->first).value(here->second, nullptr);
            if (!drawer) {
                return QStringLiteral("this spell has no damage amount the server can read");
            }
            damageAmountContext.targetPlayer = drawer;
            drawnThisPass = int(plannedDrawn.value(drawer).size()) + chainUse.drawn.value(drawer);
            // An earlier link of the pass that moved cards into the library (a hand shuffled in) leaves more
            // to draw than the library held when the pass was planned: the draws step asks for them all.
            bool refilled = false;
            for (int earlier = 0; earlier < linkIndex && earlier < supportedLinks.size(); ++earlier) {
                refilled = refilled || resolveinternal::linkTouchesLibrary(supportedLinks.at(earlier));
            }
            if (refilled) {
                int requested = chainUse.drawn.value(drawer) + libraryLedger.drawnByEffect.value(drawer);
                for (const Step &each : steps) {
                    if (each.kind == Step::Draw && each.players.contains(drawer)) {
                        requested += each.amount;
                    }
                }
                // A library still short after the refill yields only the cards it holds: the library and the
                // hand that was shuffled into it.
                const auto sizeOf = [&](const QString &zone) {
                    const Server_CardZone *z = drawer->getZones().value(zone);
                    return z ? int(z->getCards().size()) : 0;
                };
                const int available = sizeOf(ZoneNames::DECK) + sizeOf(ZoneNames::HAND);
                drawnThisPass = qMax(drawnThisPass, qMin(requested, available));
            }
        }
    }
    if (!effectsupport::amountOf(link, QStringLiteral("NumDmg"), damageAmountContext, &amount)) {
        return QStringLiteral("this spell has no damage amount the server can read");
    }
    amount += drawnThisPass;
    auto damagePlayers = [&](const QList<Server_Player *> &affected, int hurtAmount) {
        for (const Server_Player *p : affected) {
            if (!p->hasLifeCounter()) {
                return QStringLiteral("%1 has no life counter").arg(QString::fromStdString(p->getUserInfo()->name()));
            }
        }
        // T8-543: Infect deals damage to a player as poison counters instead of life loss (CR 120.3a);
        // Wither leaves a player's damage alone.
        QList<Server_Player *> hurtNow;
        for (Server_Player *p : affected) {
            if (const QString refused = damage.hitRefusal(p, nullptr, hurtAmount); !refused.isEmpty()) {
                return refused;
            }
            if (bodyFirst) {
                // S2b: the permanent-held redirect body replaces this damage (the gate was skipped for it).
                effecthandlers::DamageRedirectBodyPlan body = effecthandlers::planDamageRedirectBody(
                    game, library, players, handlerContext, effectDamageSource, effectDamageSourceController, p,
                    nullptr, hurtAmount, false, effectDamageSource, linkRetired(), damageUnpreventable);
                if (!body.refusal.isEmpty()) {
                    return body.refusal;
                }
                if (body.applied && rememberAmountLink) {
                    return QStringLiteral("a redirect body replaces this damage, so the damage dealt cannot be "
                                          "remembered; resolve it by hand");
                }
                if (body.applied) {
                    for (const std::shared_ptr<PlannedEffect> &effect : body.effects) {
                        Step step{Step::Handler, {}, 0};
                        step.effect = effect;
                        steps.append(step);
                    }
                    useUpEffect(body.retireEffectId);
                    if (const int rest = hurtAmount - body.redirected; rest > 0) {
                        const QString reason = applyPlayerDamage({p}, rest);
                        if (!reason.isEmpty()) {
                            return reason;
                        }
                    }
                    continue;
                }
                // No body matches this damage: it is dealt like any other. The gate stays skipped only
                // because the board-wide body line it would block is not this event's replacer.
            }
            const effectsupport::DamageRedirect redirect =
                effectsupport::damageRedirect(game, library, effectDamageSource, effectDamageSourceController, p,
                                              nullptr, hurtAmount, false, linkRetired());
            if (!redirect.refusal.isEmpty()) {
                return redirect.refusal;
            }
            if (redirect.applies()) {
                const QString reason = dealRedirected(redirect, hurtAmount);
                if (!reason.isEmpty()) {
                    return reason;
                }
                continue;
            }
            // FX-PREVENT: a resolved Effect that prevents all of this damage.
            if (preventedByEffect(p, nullptr, hurtAmount)) {
                if (!effectRefusal.isEmpty()) {
                    return effectRefusal;
                }
                continue;
            }
            const int replaced = replacedByPermanents(p, nullptr, hurtAmount, false);
            if (replaced <= 0) {
                continue;
            }
            const int rest = replaced; // the player's shield was used with the other lines
            if (rest == hurtAmount) {
                hurtNow.append(p);
            } else if (rest > 0) {
                const QString reason = applyPlayerDamage({p}, rest);
                if (!reason.isEmpty()) {
                    return reason;
                }
            }
        }
        if (hurtNow.isEmpty()) {
            return QString();
        }
        return applyPlayerDamage(hurtNow, hurtAmount);
    };
    dealExcessToPlayer = [&](Server_Player *victim, int hurtAmount) { return damagePlayers({victim}, hurtAmount); };
    QString reason;
    if (relativeSources) {
        const QString valid = link.param(QStringLiteral("DamageSource")).trimmed().mid(6); // "Valid <sel>"
        const rules::ValidSelector selector = rules::ValidSelector::parse(valid);
        // Every source is picked before any damage is planned.
        QList<std::pair<Server_Card *, Server_Player *>> sources;
        for (Server_Player *p : players) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                if (!serverrules::exists(permanent) || leaving.contains(permanent)) {
                    continue;
                }
                const rules::Match m = selector.matches(
                    factsOf(library, permanent, p == caster, sourcePermanent && permanent == sourcePermanent));
                if (m == rules::Match::Unknown) {
                    const QString why =
                        QStringLiteral("can't tell whether %1 is %2; resolve it by hand").arg(nameOf(permanent), valid);
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, {}, why,
                                           QStringLiteral("resolve"));
                    return why;
                }
                if (m == rules::Match::Yes) {
                    sources.append({permanent, p});
                }
            }
        }
        const bool toHost = defined == QLatin1String("Enchanted");
        for (const auto &[from, controller] : sources) {
            effectDamageSource = from;
            effectDamageSourceController = controller->getPlayerId();
            eventSourceNamed = true;
            if (const QString why = damageRefusal(from, controller == caster, api); !why.isEmpty()) {
                return why;
            }
            if (!toHost) {
                reason = damagePlayers({controller}, amount);
            } else {
                Server_Card *host = from->getParentCard();
                Server_CardZone *hostZone = host ? host->getZone() : nullptr;
                auto *hostController = hostZone ? qobject_cast<Server_Player *>(hostZone->getPlayer()) : nullptr;
                if (!hostController || !serverrules::exists(host)) {
                    continue; // nothing left for this source to damage
                }
                reason = damageCard(host, hostController, amount);
            }
            if (!reason.isEmpty()) {
                return deps.halted() ? prompts.refusal : reason;
            }
            damage.flushLifelink(); // each source's hits are one damage event
        }
    } else if (api == QLatin1String("DamageAll")) {
        // L6a: "each <card> target player controls": the one targeted player's permanents only.
        Server_Player *onlyPlayer = nullptr;
        if (targeted) {
            if (allTargets.size() != 1 || !allTargets.first().player || allTargets.first().card) {
                return QStringLiteral("DamageAll needs one targeted player; resolve it by hand");
            }
            onlyPlayer = allTargets.first().player;
        }
        if (link.has(QStringLiteral("ValidCards"))) {
            const QString valid = link.param(QStringLiteral("ValidCards"));
            // SELX: the selector's X, Y or named-value stat test is bound from this resolve's SVars.
            rules::ValidSelector selector = rules::ValidSelector::parseWithSVars(valid, handlerContext.svars, true);
            if (!selector.isSupported()) {
                return QStringLiteral("this selector can't be read; resolve it by hand");
            }
            if (const QString why = effectsupport::bindSelectorX(selector, valid, handlerContext); !why.isEmpty()) {
                return why;
            }
            for (Server_Player *p : players) {
                if (onlyPlayer && p != onlyPlayer) {
                    continue;
                }
                Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
                for (Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
                    if (!serverrules::exists(permanent)) {
                        continue; // PHASING
                    }
                    rules::CardFacts permanentFacts =
                        factsOf(library, permanent, p == caster, sourcePermanent && permanent == sourcePermanent);
                    effectsupport::applyEffectTargetFacts(permanentFacts, handlerContext, permanent);
                    if (onlyPlayer) {
                        permanentFacts.targetPlayerKnown = true;
                        permanentFacts.controlledByTarget = true;
                    }
                    // ARCBOND: `!IsRemembered` needs the resolve's memory, or the source's stored one.
                    if (remembered.produced || !remembered.cards.isEmpty()) {
                        permanentFacts.rememberedKnown = true;
                        permanentFacts.isRemembered = remembered.cards.contains(permanent);
                    } else if (sourcePermanent && sourcePermanent->isRememberedKnown()) {
                        permanentFacts.rememberedKnown = true;
                        permanentFacts.isRemembered = sourcePermanent->getRememberedCards().contains(permanent);
                    }
                    effectsupport::applyRememberedPlayers(permanentFacts, &remembered, p);
                    effectsupport::applySpellChosenType(permanentFacts,
                                                        &remembered); // the colour this spell chose
                    if (caster && caster->getGame()) {
                        // Q1c: `blockingSource` / `blockedBySource` read the source's combat entry.
                        serverrules::fillCombatRelations(permanentFacts, permanent, sourcePermanent, nullptr,
                                                         caster->getGame()->getCombat(), caster, &remembered.cards);
                    }
                    const rules::Match m = selector.matches(permanentFacts);
                    if (m == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether %1 is %2; resolve it by hand")
                            .arg(nameOf(permanent), valid);
                    }
                    if (m == rules::Match::Yes) {
                        reason = damageCard(permanent, p, amount);
                        if (!reason.isEmpty()) {
                            return deps.halted() ? prompts.refusal : reason;
                        }
                    }
                }
            }
        }
        if (link.has(QStringLiteral("ValidPlayers"))) {
            reason = damagePlayers(definedPlayers(link.param(QStringLiteral("ValidPlayers")).trimmed()), amount);
        }
    } else if (targeted && link.has(QStringLiteral("DividedAsYouChoose"))) {
        // Divided damage: the caster splits the total among the targets (at least 1 each) through a DIVIDE
        // prompt. One target takes it all without asking. Answers are replayed like any other prompt.
        const auto read = effectsupport::readCount(link, QStringLiteral("DividedAsYouChoose"), handlerContext);
        if (!read) {
            return QStringLiteral("this spell has no divided amount the server can read");
        }
        const int total = *read;
        QList<Target> hit; // stays empty with nothing to divide: no target is dealt damage
        for (const Target &each : allTargets) {
            if (total > 0 && (each.card || each.player)) {
                hit.append(each);
            }
        }
        if (hit.size() > total) {
            return QStringLiteral("%1 targets share only %2 damage, but each needs at least 1; resolve it by hand")
                .arg(hit.size())
                .arg(total);
        }
        QList<int> split;
        if (!divideAmong(hit, total, QStringLiteral("damage"), split)) {
            return prompts.refusal; // empty when cursor->needed holds the question to ask
        }
        for (int i = 0; i < hit.size() && i < split.size(); ++i) {
            if (hit[i].card) {
                reason = damageCard(hit[i].card, hit[i].controller, split[i]);
                if (!reason.isEmpty()) {
                    return deps.halted() ? prompts.refusal : reason;
                }
            } else if (split[i] > 0) {
                if (!hit[i].player->hasLifeCounter()) {
                    return QStringLiteral("%1 has no life counter").arg(hit[i].player->getPlayerName());
                }
                if (const QString refused = damage.hitRefusal(hit[i].player, nullptr, split[i]); !refused.isEmpty()) {
                    return refused;
                }
                const effectsupport::DamageRedirect redirect =
                    effectsupport::damageRedirect(game, library, effectDamageSource, effectDamageSourceController,
                                                  hit[i].player, nullptr, split[i], false, linkRetired());
                if (!redirect.refusal.isEmpty()) {
                    return redirect.refusal;
                }
                if (redirect.applies()) {
                    reason = dealRedirected(redirect, split[i]);
                    if (!reason.isEmpty()) {
                        return deps.halted() ? prompts.refusal : reason;
                    }
                    continue;
                }
                if (preventedByEffect(hit[i].player, nullptr, split[i])) {
                    if (!effectRefusal.isEmpty()) {
                        return effectRefusal;
                    }
                    continue;
                }
                const int replaced = replacedByPermanents(hit[i].player, nullptr, split[i], false);
                if (replaced <= 0) {
                    continue;
                }
                const int rest = replaced; // the player's shield was used with the other lines
                if (rest <= 0) {
                    continue;
                }
                const QString reason = applyPlayerDamage({hit[i].player}, rest);
                if (!reason.isEmpty()) {
                    return reason;
                }
            }
        }
    } else if (targeted || earliertargets::names(defined)) {
        // Every arrow's target takes the damage (Defined$ Targeted: the earlier link's, still in allTargets):
        // cards one by one, then the players together.
        QList<Server_Player *> hurtPlayers;
        // DIVIDE-EVENLY: the total is shared by the targets still legal now, rounded down.
        if (link.has(QStringLiteral("DivideEvenly"))) {
            const auto hit = std::count_if(allTargets.cbegin(), allTargets.cend(),
                                           [](const Target &each) { return each.card || each.player; });
            amount = hit > 0 ? amount / static_cast<int>(hit) : 0;
        }
        for (const Target &each : allTargets) {
            if (each.card) {
                reason = damageCard(each.card, each.controller, amount);
                if (!reason.isEmpty()) {
                    return deps.halted() ? prompts.refusal : reason;
                }
            } else if (each.player) {
                hurtPlayers.append(each.player);
            }
        }
        if (!hurtPlayers.isEmpty() && (amount > 0 || !link.has(QStringLiteral("DivideEvenly")))) {
            reason = damagePlayers(hurtPlayers, amount);
        }
    } else if (rules::DefinedSpec::isAttackedDefenderForm(defined)) {
        // The attacked player, or the planeswalker it attacks instead (a planeswalker's controller is not
        // hurt). A battle, or a record without the attack, is dealt by hand.
        if (!card->isOfferedTrigger() || card->getOfferedEvent().defendingPlayer < 0) {
            return QStringLiteral("there is no attack to read the defender from; deal the damage by hand");
        }
        const TriggerEventRecord &attack = card->getOfferedEvent();
        auto *defender = qobject_cast<Server_Player *>(game->getPlayers().value(attack.defendingPlayer));
        if (attack.defendingCardId >= 0 && !attack.defendingIsPlaneswalker) {
            return QStringLiteral("the attacked permanent is a battle; deal the damage by hand");
        }
        if (attack.defendingCardId >= 0) {
            Server_CardZone *table = defender ? defender->getZones().value(ZoneNames::TABLE) : nullptr;
            Server_Card *walker = table ? table->getCard(attack.defendingCardId) : nullptr;
            if (walker && serverrules::exists(walker)) {
                reason = damageCard(walker, defender, amount);
            }
        } else if (defender && !defender->getConceded()) {
            reason = damagePlayers({defender}, amount);
        }
    } else if (Target hit; resolvearms::triggeredTargetPermanent(arm, defined, hit)) {
        if (hit.card) {
            reason = damageCard(hit.card, hit.controller, amount);
        }
    } else {
        // DAMAGE-DEFINED: Self, Enchanted, Equipped, Remembered, TriggeredCard, TriggeredAttacker; false
        // falls back to the player-named forms (You, Opponent, ...).
        QList<EffectTarget> definedCards;
        QString definedReason;
        // FOREACH-OPPONENT: remembered players with no remembered card are the ones damaged (the opponents
        // whose coin flip lost).
        const bool rememberedPlayersOnly =
            defined == QLatin1String("Remembered") && remembered.playersProduced && !remembered.produced;
        if (!rememberedPlayersOnly &&
            resolvearms::resolveDamageDefinedCards(arm, defined, definedCards, definedReason)) {
            if (!definedReason.isEmpty()) {
                return definedReason;
            }
            if (link.has(QStringLiteral("DividerOnResolution"))) {
                // DIVIDER-ON-RESOLUTION: the decider (the parent target's controller) may decline, then
                // divides the amount among the cards as this resolves (any number of them, none included).
                // Support admits only ParentTargetedController for both, so the controller is read here.
                Server_Player *decider = handlerContext.parentTargetController;
                if (!decider) {
                    const QString why = QStringLiteral("who divides this damage can't be told; deal it by hand");
                    gaplog::noteResolveGap(game, QStringLiteral("refused:resolve"), nameOf(card), {}, link.api, why,
                                           QStringLiteral("resolve"));
                    return why;
                }
                QList<Target> hit;
                for (const EffectTarget &each : definedCards) {
                    if (each.card && serverrules::exists(each.card)) {
                        Target t;
                        t.card = each.card;
                        t.controller = each.controller;
                        hit.append(t);
                    }
                }
                if (hit.isEmpty() || amount <= 0) {
                    definedCards.clear(); // nothing to divide among: nobody is asked
                } else {
                    PromptSpec may =
                        confirmPrompt(decider->getPlayerId(),
                                      QStringLiteral("Do you want to deal %1 damage divided among the remembered "
                                                     "creatures for %2?")
                                          .arg(amount)
                                          .arg(nameOf(card)));
                    QStringList mayKeys;
                    if (!handlerContext.ask(may, mayKeys)) {
                        return prompts.refusal; // empty when the cursor holds the question
                    }
                    definedCards.clear();
                    if (mayKeys.value(0) == QLatin1String("yes")) {
                        QList<int> split;
                        if (!divideAmong(hit, amount, QStringLiteral("damage"), split, decider, 0)) {
                            return prompts.refusal;
                        }
                        for (int i = 0; i < hit.size() && i < split.size(); ++i) {
                            if (split[i] > 0) {
                                reason = damageCard(hit[i].card, hit[i].controller, split[i]);
                                if (!reason.isEmpty()) {
                                    return deps.halted() ? prompts.refusal : reason;
                                }
                            }
                        }
                    }
                }
            }
            for (const EffectTarget &each : definedCards) {
                reason = damageCard(each.card, each.controller, amount);
                if (!reason.isEmpty()) {
                    return deps.halted() ? prompts.refusal : reason;
                }
            }
        } else {
            reason = damagePlayers(definedPlayers(defined), amount);
        }
    }
    damageLinkRetired.reset();
    if (!reason.isEmpty()) {
        return deps.halted() ? prompts.refusal : reason;
    }
    // EXCESS-DAMAGE: the link's totals are readable by the links after it (even 0: a Branch on the SVar
    // takes its false arm), and RememberRedirectedExcess$ remembers the redirected part as a number.
    if (!excessSVar.isEmpty()) {
        handlerContext.setSVar(excessSVar, QStringLiteral("Number$%1").arg(excessStored));
    }
    if (rememberRedirectedExcess) {
        remembered.amount = excessRedirected;
        remembered.produced = true;
    }
    if (const QString dying = resolvearms::planDyingExile(arm, link); !dying.isEmpty()) {
        return dying;
    }
    resolvearms::rememberDamaged(arm, link, damagedByLink, damagedPlayersByLink);
    if (link.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True")) {
        // RememberAmount$ True: the damage this link really dealt is the remembered number
        // (`Count$RememberedNumber`), a known 0 when prevention left nothing.
        remembered.produced = true;
        remembered.amount = remembered.amount.value_or(0) + damageDealtByLink;
    }
    damage.flushLifelink(); // one life gain for all the damage this source dealt in the link
    ++arm.supportedEffects;

    return std::nullopt;
}

} // namespace resolvearms
