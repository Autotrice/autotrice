// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// DayTime: the support side. The resolve side is game/effects/day_time_handler.cpp in the network library.
//
// "It becomes day" / "it becomes night" (CR 730): `Value$ Day` or `Night` sets that state, `Value$ Switch` flips it
// (night becomes day, everything else becomes night - The Celestus). The game keeps one day/night state; a change
// notes a Mode$ DayTimeChanges event.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkDayTime(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Value"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const QString value = ability.param(QStringLiteral("Value")).trimmed();
    if (value != QLatin1String("Day") && value != QLatin1String("Night") && value != QLatin1String("Switch")) {
        reasons.append(QStringLiteral("param:DayTime.Value"));
    }
    return reasons;
}

} // namespace

void registerDayTimeChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkDayTime);
    check.changesBoard = true;
    registry.add(QStringLiteral("DayTime"), check);
}

} // namespace rules
