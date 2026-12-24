// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_OPTIONAL_ATTACK_COST_H
#define COCKATRICE_RULES_OPTIONAL_ATTACK_COST_H

#include "card_script.h"
#include "static_condition.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// Offered-trigger sentinel index for the offer an `OptionalAttackCost` static puts on its controller's stack when the
/// creature is declared as an attacker. Resolving the offer pays the cost and runs the static's `Trigger$` SVar;
/// moving it away declines. Above kImmediateTriggerOffer (92000) and kGrantedTriggerOffer (92001), below Effect triggers.
constexpr int kAttackCostOffer = 93000;

/**
 * `S:Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Exert<1/CARDNAME> [| Trigger$ <SVar>] [| IsPresent$
 * <condition>]`: "you may exert CARDNAME as it attacks. When you do, <effect>". Only the creature's own static with an
 * exert cost is read; another selector or another cost keeps the line unsupported. A `StaticCondition` gate
 * (`IsPresent$`, `Condition$`, `CheckSVar$`) is accepted: the server judges it on the board before offering the cost
 * (Combat Celebrant's `IsPresent$ Creature.Self+notExertedThisTurn`).
 *
 * `Cost$ Enlist` (CR 702.154) is the same offer with the Enlist cost: "as this creature attacks, you may tap a
 * nonattacking creature you control without summoning sickness. When you do, add its power to this creature's until end
 * of turn." CardScript::parse expands a printed `K:Enlist` into this line; the resolve link is `DB$ AttackEnlist`.
 */
struct OptionalAttackCost
{
    bool present = false;  ///< a Mode$ OptionalAttackCost line
    bool enlist = false;   ///< the cost is Enlist (else the exert form)
    QString triggerSvar;   ///< the SVar run when the cost is paid (empty: paying has no further effect)
    StaticCondition condition; ///< the gate the offer holds under; not conditional when none
    QStringList reasons;   ///< stable reasons (`param:...`, `cost:...`, `valid:...`)

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// The link the resolver runs for the offer: `DB$ AttackExert [| SubAbility$ <triggerSvar>]`, or
    /// `DB$ AttackEnlist [| SubAbility$ <triggerSvar>]` for the Enlist cost.
    [[nodiscard]] ScriptAbility resolveLink() const;

    static OptionalAttackCost parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
