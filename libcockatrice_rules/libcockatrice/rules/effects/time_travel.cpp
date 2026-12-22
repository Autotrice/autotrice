// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TimeTravel: the support side. The resolve side is game/effects/time_travel_handler.cpp in the network library.

#include "../effect_registry.h"

namespace rules
{

namespace
{

/// `DB$ TimeTravel` takes no parameters: the caster answers for each suspended card they own and each permanent they
/// control with a time counter. A target or anything else keeps the link manual.
QStringList checkTimeTravel(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed;
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    return reasons;
}

} // namespace

void registerTimeTravelChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkTimeTravel;
    check.changesBoard = true;
    registry.add(QStringLiteral("TimeTravel"), check);
}

} // namespace rules
