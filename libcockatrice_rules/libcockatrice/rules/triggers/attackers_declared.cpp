// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ AttackersDeclared: the attackers were confirmed, once per declaration however many creatures attack.
// Mode$ AttackersDeclaredOneTarget: the same, once per attacked player or planeswalker (per attacking player). The
// effect reads that target (Defined$ / TokenAttacking$ TriggeredAttackedTarget) and the attacker's controller
// (TriggeredAttackingPlayer). The server emits one event per declared attacker; Once::PerDefender keeps it to one offer
// per target, and the event's subject is an attacker that attacks that target.
// ValidAttackers$ (any attacker passing it), AttackingPlayer$ and AttackedTarget$ are judged; the server emits one
// AttackersDeclared event per declared attacker and the mode's Once::PerWatcher keeps it to one offer. The
// ValidAttackersAmount$ (EQ/GE/... N literal) counts the declaration's attackers passing ValidAttackers$ (OneTarget:
// those at the same target); CheckSVar$ / IsPresent$ are the shared gate in trigger_spec.cpp.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseAttackersDeclared(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = trigger.api == QLatin1String("AttackersDeclaredOneTarget")
                     ? TriggerSpec::Event::AttackersDeclaredOneTarget
                     : TriggerSpec::Event::AttackersDeclared;
    spec.attacks = AttacksSpec::parse(trigger);
    spec.selfOnly = spec.attacks.selfOnly;
    spec.validCard = spec.attacks.attackers;
    spec.unsupported.append(spec.attacks.unsupported);
    eventparams::readDesignation(trigger, spec);
}

bool declaredMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    const AttacksSpec &attacks = spec.attacks;
    if (attacks.attackingPlayer == AttacksSpec::Who::You && !context.facts.youControl) {
        return false;
    }
    if (attacks.attackingPlayer == AttacksSpec::Who::Opponent && context.facts.youControl) {
        return false;
    }
    if (attacks.attackingPlayer == AttacksSpec::Who::EnchantedBy && !context.attackerControllerIsEnchantedPlayer) {
        return false;
    }
    if (attacks.firstCombat && !context.firstCombat) {
        return false;
    }
    if (!attacks.attacked.any && !attacks.attacked.accepts(attackedFactsOf(context))) {
        return false;
    }
    // `EnchantedBy Aura.YouCtrl`: the server repeats the event once per controller of an Aura on the attacker, naming
    // that player as the event's source; Once keeps the trigger to one offer.
    if (attacks.enchantedByYourAura && !context.sourceIsController) {
        return false;
    }
    if (spec.validCard.matches(context.facts) != Match::Yes) {
        return false;
    }
    if (attacks.hasAmount) {
        int count = 0;
        for (int i = 0; i < context.declared.size(); ++i) {
            count +=
                declaredAttackerCounts(attacks, context, i) && spec.validCard.matches(context.declared[i]) == Match::Yes
                    ? 1
                    : 0;
        }
        return attacks.amountHolds(count);
    }
    return true;
}

} // namespace

AttackTargets::Facts attackedFactsOf(const TriggerContext &context)
{
    AttackTargets::Facts facts;
    facts.kind = !context.attackedKnown           ? AttackTargets::Kind::Battle
                 : context.attackedIsPlaneswalker ? AttackTargets::Kind::Planeswalker
                                                  : AttackTargets::Kind::Player;
    facts.controlledByYou = context.attackedYours;
    facts.isMonarch = context.attackedIsMonarch;
    facts.hasMostLife = context.attackedHasMostLife;
    facts.hasMoreLifeThanYou = context.attackedHasMoreLifeThanYou;
    facts.enchantedByYou = context.attackedEnchantedByYou;
    facts.isEffectSource = context.attackedIsEffectSource;
    facts.isPoisoned = context.attackedIsPoisoned;
    facts.hasInitiative = context.attackedHasInitiative;
    facts.landsControlled = context.attackedLandsControlled;
    facts.hasMoreLifeThanAnotherOpponent = context.attackedHasMoreLifeThanAnotherOpponent;
    return facts;
}

bool declaredAttackerCounts(const AttacksSpec &attacks, const TriggerContext &context, int index)
{
    if (attacks.attacked.any) {
        return true;
    }
    return index >= 0 && index < context.declaredAttacked.size() &&
           attacks.attacked.accepts(context.declaredAttacked[index]);
}

void registerAttackersDeclaredTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AttackersDeclared");
    mode.apis = {QStringLiteral("AttackersDeclared")};
    mode.parse = parseAttackersDeclared;
    mode.checksChain = true;

    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::AttackersDeclared;
    rule.matches = declaredMatches;
    rule.subjectIsAttacker = true;
    rule.subjectIsLive = true;
    rule.once = TriggerEventRule::Once::PerWatcher;
    rule.defaultText = QStringLiteral("Whenever creatures attack.");
    mode.events.append(rule);
    registry.add(mode);

    TriggerMode oneTarget = mode;
    oneTarget.name = QStringLiteral("AttackersDeclaredOneTarget");
    oneTarget.apis = {QStringLiteral("AttackersDeclaredOneTarget")};
    oneTarget.events.clear();
    rule.event = TriggerSpec::Event::AttackersDeclaredOneTarget;
    rule.once = TriggerEventRule::Once::PerDefender;
    rule.defaultText = QStringLiteral("Whenever creatures attack one player or planeswalker.");
    oneTarget.events.append(rule);
    registry.add(oneTarget);
}

} // namespace rules
