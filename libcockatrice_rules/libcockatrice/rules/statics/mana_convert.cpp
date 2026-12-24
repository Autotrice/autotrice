// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../mana_convert_spec.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// MANA-CONVERT: the server applies a supported line whenever it checks or pays a mana cost (CostPayer, ManaTapper).
bool checkManaConvert(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    const ManaConvertStatic spec = ManaConvertStatic::parse(ability);
    if (!spec.present) {
        return false;
    }
    for (const QString &reason : spec.reasons) {
        reasons.append(QStringLiteral("static:ManaConvert:") + reason);
    }
    // The remembered set, `Spell.MayPlaySource` and `AffectedZone$` are read only from an Effect's static
    // (effect_static.cpp); on a permanent's `S:` line they would cover nothing or ignore the zone.
    if (spec.remembered || spec.mayPlaySource || ability.has(QStringLiteral("AffectedZone"))) {
        reasons.append(QStringLiteral("static:ManaConvert:effect-only"));
        return true;
    }
    return true;
}

} // namespace statics
} // namespace rules
