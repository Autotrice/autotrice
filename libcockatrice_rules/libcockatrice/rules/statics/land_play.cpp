// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "static_checks.h"

#include "../cast_restriction.h"
#include "../land_play_static.h"

namespace rules
{
namespace statics
{

/// AdjustLandPlays$ on a continuous static, and the CantPlayLand part of a combined line. Supported lines are read
/// by the server (maxLandPlays); the rest fall through to checkContinuous, which names what is in the way.
bool checkLandPlays(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    const LandPlayStatic spec = LandPlayStatic::parse(ability);
    if (!spec.present) {
        return false;
    }
    if (ability.api.contains(QLatin1Char(','))) {
        // COMBINED-STATIC: a `Continuous`-led line (`Continuous,CantPlayLand,CantBeCast`) hosts one static per mode.
        // The land part is read here and the cast part by CastRestriction; either part's reasons keep the line manual.
        const CastRestrictionStatic cast = CastRestrictionStatic::parse(ability);
        for (const QString &reason : cast.reasons) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        for (const QString &reason : spec.reasons) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        return true;
    }
    return spec.isSupported();
}

} // namespace statics
} // namespace rules
