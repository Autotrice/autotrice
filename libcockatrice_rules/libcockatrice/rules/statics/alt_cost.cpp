// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../alt_cast_spec.h"
#include "../cost_modifier.h"
#include "static_checks.h"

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
        // ALT-COST-OTHERS: a battlefield permanent's cost for the controller's spells (Fist of Suns, Rooftop Storm) is
        // read at payment (server_mana grantedAltCostsFor). Another source zone, or one that is not about a spell the
        // payer casts, is not.
        const bool readAtPayment =
            !ability.has(QStringLiteral("EffectZone")) ||
            ability.param(QStringLiteral("EffectZone")).trimmed() == QLatin1String("Battlefield");
        if (alt.forOtherSpells && !readAtPayment) {
            reasons.append(QStringLiteral("static:AlternativeCost:other-spells"));
        }
        for (const QString &reason : alt.reasons) {
            reasons.append(QStringLiteral("static:AlternativeCost:") + reason);
        }
        return true;
    }
    // The first equip ability each turn costs {0} (Forge Anew, Bruenor Battlehammer); the server prices it. Any other
    // Activated.* form (Cycling, Crew, PowerUp) is not claimed and stays refused.
    if (ability.api == QLatin1String("AlternativeCost") && ability.kind == QLatin1String("Mode") &&
        ability.param(QStringLiteral("ValidSA")).trimmed() == QLatin1String("Activated.Equip")) {
        // Any other shape (no first-activation check, another cost, another condition) is not claimed: the generic
        // `static:AlternativeCost` refusal stands.
        const AlternativeCostStatic alt = AlternativeCostStatic::parse(ability, face.svars);
        if (alt.firstEquipFree && alt.reasons.isEmpty()) {
            return true;
        }
    }
    return false;
}

} // namespace statics
} // namespace rules
