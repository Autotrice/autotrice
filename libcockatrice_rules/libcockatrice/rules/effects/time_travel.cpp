// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TimeTravel: the support side. The resolve side is game/effects/time_travel_handler.cpp in the network library.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

/// `DB$ TimeTravel` lets the caster answer for each suspended card they own and each permanent they control with a
/// time counter. `Amount$ N` repeats that pass N times ("time travel three times"); only a positive literal is read,
/// since the server plans each pass. A target or anything else keeps the link manual.
QStringList checkTimeTravel(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Amount"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("Amount"))) {
        bool ok = false;
        const int passes = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        // Keep in sync with kMaxPasses in game/effects/time_travel_handler.cpp.
        if (!ok || passes < 1 || passes > 10) {
            reasons.append(QStringLiteral("param:TimeTravel.Amount"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    return reasons;
}

} // namespace

void registerTimeTravelChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkTimeTravel);
    check.changesBoard = true;
    registry.add(QStringLiteral("TimeTravel"), check);
}

} // namespace rules
