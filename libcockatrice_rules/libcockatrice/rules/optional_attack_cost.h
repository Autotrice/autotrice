// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_OPTIONAL_ATTACK_COST_H
#define COCKATRICE_RULES_OPTIONAL_ATTACK_COST_H

#include "card_script.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// Offered-trigger sentinel index for the offer an `OptionalAttackCost` static puts on its controller's stack when the
/// creature is declared as an attacker. Resolving the offer pays the cost and runs the static's `Trigger$` SVar;
/// moving it away declines. Above kImmediateTriggerOffer (92000) and kGrantedTriggerOffer (92001), below Effect triggers.
constexpr int kAttackCostOffer = 93000;

/**
 * `S:Mode$ OptionalAttackCost | ValidCard$ Card.Self | Cost$ Exert<1/CARDNAME> [| Trigger$ <SVar>]`: "you may exert
 * CARDNAME as it attacks. When you do, <effect>". Only the creature's own static with an exert cost is read; a gate
 * (`IsPresent$`), another selector or another cost keeps the line unsupported.
 */
struct OptionalAttackCost
{
    bool present = false;  ///< a Mode$ OptionalAttackCost line
    QString triggerSvar;   ///< the SVar run when the cost is paid (empty: paying has no further effect)
    QStringList reasons;   ///< stable reasons (`param:...`, `cost:...`, `valid:...`)

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// The link the resolver runs for the offer: `DB$ AttackExert [| SubAbility$ <triggerSvar>]`.
    [[nodiscard]] ScriptAbility resolveLink() const;

    static OptionalAttackCost parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
