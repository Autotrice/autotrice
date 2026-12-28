// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../cant_target.h"

#include "../cant_prevent_static.h"
#include "../life_static.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// Mode$ CantTarget (CANT-TARGET), the life locks (CantChangeLife / CantGainLife / CantLoseLife)
/// and Mode$ CantPreventDamage.
bool checkCantTarget(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    if (const LifeStatic life = LifeStatic::parse(ability); life.present) {
        for (const QString &reason : life.reasons) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        if (life.rememberedPlayer) {
            // Only an Effect remembers players; a printed line has no set to read.
            reasons.append(QStringLiteral("static:") + ability.api + QStringLiteral(":player:Player.IsRemembered"));
        }
        return true;
    }
    if (const CantPreventStatic prevent = CantPreventStatic::parse(ability, &face.svars); prevent.present) {
        for (const QString &reason : prevent.reasons) {
            reasons.append(QStringLiteral("static:CantPreventDamage:") + reason);
        }
        if (prevent.affectedRemembered) {
            // Only an Effect remembers cards; a printed line has no set to read.
            reasons.append(QStringLiteral("static:CantPreventDamage:param:CantPreventDamage.Affected"));
        }
        return true;
    }
    // IGNORE-PROTECTION: the server reads a printed line from the face-up permanent carrying it
    // (ignoresTargetProtection). A remembered Activator$ needs an Effect's remembered players, so it stays manual.
    if (const IgnoreProtectionStatic ignore = IgnoreProtectionStatic::parse(ability); ignore.present) {
        if (ignore.isSupported() && !ignore.rememberedActivator) {
            return true;
        }
        reasons.append(QStringLiteral("static:mode.") + ability.api);
        for (const QString &reason : ignore.reasons) {
            reasons.append(QStringLiteral("static:") + ability.api + QLatin1Char(':') + reason);
        }
        return true;
    }
    // MUST-TARGET: the server judges the targets of a spell or activated ability against the static
    // (server_cant_target).
    if (const MustTargetStatic must = MustTargetStatic::parse(ability); must.present) {
        for (const QString &reason : must.reasons) {
            reasons.append(QStringLiteral("static:MustTarget:") + reason);
        }
        return true;
    }
    const CantTargetStatic spec = CantTargetStatic::parse(ability);
    if (!spec.present) {
        return false;
    }
    for (const QString &reason : spec.reasons) {
        reasons.append(QStringLiteral("static:CantTarget:") + reason);
    }
    return true;
}

} // namespace statics
} // namespace rules
