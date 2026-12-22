// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../panharmonicon_static.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// Panharmonicon-style extra triggers, and their inverse (Mode$ DisableTriggers: Torpor Orb, Hushbringer).
bool checkPanharmonicon(const CardFace &, const ScriptAbility &ability, QStringList &reasons)
{
    const PanharmoniconStatic spec = PanharmoniconStatic::parse(ability);
    if (!spec.isPanharmonicon) {
        return false;
    }
    // The server offers a matching trigger one more time per doubler (offerTriggers); DisableTriggers drops it.
    for (const QString &reason : spec.reasons) {
        reasons.append(QStringLiteral("static:Panharmonicon:") + reason);
    }
    return spec.isSupported();
}

} // namespace statics
} // namespace rules
