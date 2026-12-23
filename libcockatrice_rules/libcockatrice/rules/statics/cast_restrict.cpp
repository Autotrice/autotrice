// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../cast_restriction.h"

namespace rules
{
namespace statics
{

/// CantBeCast / CantBeActivated / CastWithFlash (CAST-RESTRICT). A combined `CantAttack,CantBlock,CantBeActivated`
/// is judged by checkCombatRestriction, which drops its CantBeActivated part when this parse reads it.
bool checkCastRestriction(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.api.contains(QLatin1Char(',')) &&
        !ability.api.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(QLatin1String("CantBeCast"))) {
        return false; // the combat / activation parts keep their own readers
    }
    const CastRestrictionStatic spec = CastRestrictionStatic::parse(ability);
    if (!spec.present()) {
        return false;
    }
    if (spec.commandZone) {
        // Only an Effect's own static lives in the command zone; on a card it never applies.
        reasons.append(QStringLiteral("static:CastWithFlash:zone:Command"));
    }
    for (const QString &reason : spec.reasons) {
        reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
    }
    return true;
}

} // namespace statics
} // namespace rules
