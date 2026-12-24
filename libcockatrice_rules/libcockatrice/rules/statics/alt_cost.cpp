// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../alt_cast_spec.h"
#include "../cost_modifier.h"

namespace rules
{
namespace statics
{

/// AlternativeCost on spells (ALT-COST).
bool checkAlternativeCost(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    // ALT-COST: an alternative cost the payer picks in Command_PayCost (alt_cost); one it can read is supported, one it
    // can't stays manual with the part that is unreadable. The Activated.* forms (Unearth) are not this.
    if (ability.api == QLatin1String("AlternativeCost") && ability.kind == QLatin1String("Mode") &&
        ability.param(QStringLiteral("ValidSA")).trimmed().startsWith(QLatin1String("Spell"))) {
        const AlternativeCostStatic alt = AlternativeCostStatic::parse(ability, face.svars);
        if (alt.forOtherSpells) {
            // A cost a permanent grants to other spells (Rooftop Storm): the payment doesn't look for it there.
            reasons.append(QStringLiteral("static:AlternativeCost:other-spells"));
        }
        for (const QString &reason : alt.reasons) {
            reasons.append(QStringLiteral("static:AlternativeCost:") + reason);
        }
        return true;
    }
    return false;
}

} // namespace statics
} // namespace rules
