// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGERS_BLOCKS_H
#define COCKATRICE_RULES_TRIGGERS_BLOCKS_H

// Parsing the block trigger modes (AttackerBlocked, AttackerBlockedByCreature, AttackerUnblocked) share, and the
// combat facts they judge: the blockers of an attacker, the blocked attacker and the attacked defender.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{
namespace blockparams
{

/// `ValidCard$` is the attacker, `ValidBlocker$` the blocker (@p withBlocker); either may be absent (any creature).
/// @p extraKnown names further parameters the mode reads itself.
inline void parseBlock(const ScriptAbility &trigger,
                       TriggerSpec &spec,
                       TriggerSpec::Event event,
                       const QString &mode,
                       bool withBlocker,
                       const QStringList &extraKnown = {},
                       bool skipOptionalDecider = false)
{
    spec.event = event;
    QSet<QString> known = {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"};
    if (withBlocker) {
        known.insert(QStringLiteral("ValidBlocker"));
    }
    for (const QString &key : extraKnown) {
        known.insert(key);
    }
    eventparams::checkParams(trigger, spec, mode, known, skipOptionalDecider);
    QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (valid.isEmpty()) {
        valid = QStringLiteral("Card");
    }
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
    if (withBlocker) {
        QString blocker = trigger.param(QStringLiteral("ValidBlocker")).trimmed();
        if (blocker.isEmpty()) {
            blocker = QStringLiteral("Card");
        }
        spec.validBlocker = eventparams::cardSelector(blocker, spec, QStringLiteral("ValidBlocker"));
    }
}

/// AttackerBlocked: `ValidBlockerAmount$ GE2`, a literal compare on how many of the attacker's blockers pass
/// `ValidBlocker$`. An SVar operand stays manual (nothing measures it when the offer is made).
inline void parseBlockerAmount(const ScriptAbility &trigger, TriggerSpec &spec)
{
    if (!trigger.has(QStringLiteral("ValidBlockerAmount"))) {
        return;
    }
    ConditionCompare compare;
    if (ConditionCompare::parse(trigger.param(QStringLiteral("ValidBlockerAmount")).trimmed(), compare) &&
        compare.operandSVar.isEmpty()) {
        spec.hasBlockerAmount = true;
        spec.blockerAmount = compare;
        return;
    }
    spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ValidBlockerAmount"));
}

/// How many of the attacker's blockers pass the spec's `ValidBlocker$`.
inline int matchingBlockers(const TriggerSpec &spec, const TriggerContext &context)
{
    int count = 0;
    for (const CardFacts &blocker : context.blockers) {
        count += spec.validBlocker.matches(blocker) == Match::Yes ? 1 : 0;
    }
    return count;
}

/// AttackerUnblocked: `ValidDefender$` (or its plural spelling `ValidDefenders$`) names the attacked player or
/// planeswalker with the words `Attacked$` uses (`You`, `Player`, `Planeswalker.YouCtrl`, the property forms). A word
/// the server can't answer stays manual.
inline void parseValidDefender(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const QString key = trigger.has(QStringLiteral("ValidDefender")) ? QStringLiteral("ValidDefender")
                                                                     : QStringLiteral("ValidDefenders");
    if (!trigger.has(key)) {
        return;
    }
    // A life comparison (`Opponent.lifeGTX`) is answered only for the AttackersDeclared batch events: an
    // AttackerUnblocked offer fills no AttackTargets::Facts::lifeHolds, so it would never fire. It stays manual.
    if (!AttackTargets::parse(trigger.param(key).trimmed(), spec.validDefender) ||
        !spec.validDefender.lifeProps().isEmpty()) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QLatin1Char('.') + key);
    }
}

/// AttackerUnblockedOnce: `ValidAttackingPlayer$` names whose creature attacked, with the `AttackingPlayer$` words
/// (`You`, `Opponent`/`Player.Opponent` or any player), judged against the watcher's controller.
inline void parseAttackingPlayer(const ScriptAbility &trigger, TriggerSpec &spec)
{
    if (!trigger.has(QStringLiteral("ValidAttackingPlayer"))) {
        return;
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidAttackingPlayer")), spec.attackingPlayer)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ValidAttackingPlayer"));
    }
}

/// The attacked player or planeswalker as AttackTargets reads it, from what the server knows at the attack.
inline AttackTargets::Facts defenderFacts(const TriggerContext &context)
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
    return facts;
}

} // namespace blockparams
} // namespace rules

#endif
