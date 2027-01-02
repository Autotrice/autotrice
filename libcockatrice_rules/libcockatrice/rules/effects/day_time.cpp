// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// DayTime: the support side. The resolve side is game/effects/day_time_handler.cpp in the network library.
//
// "It becomes day" / "it becomes night" (CR 730): `Value$ Day` or `Night` sets that state, `Value$ Switch` flips it
// (night becomes day, everything else becomes night - The Celestus). The game keeps one day/night state; a change
// notes a Mode$ DayTimeChanges event.

#include "../check_context.h"
#include "../effect_registry.h"
#include "day_time_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

DayTimeSpec DayTimeSpec::parse(const ScriptAbility &ability)
{
    DayTimeSpec spec;
    spec.rawValue = ability.param(QStringLiteral("Value")).trimmed();
    if (spec.rawValue == QLatin1String("Day")) {
        spec.value = Value::Day;
    } else if (spec.rawValue == QLatin1String("Night")) {
        spec.value = Value::Night;
    } else if (spec.rawValue == QLatin1String("Switch")) {
        spec.value = Value::Switch;
    }
    return spec;
}

std::shared_ptr<const DayTimeSpec> DayTimeSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<DayTimeSpec>(link, &DayTimeSpec::parse);
}

namespace
{

QStringList checkDayTime(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Value"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const DayTimeSpec> spec = DayTimeSpec::cached(ability);
    if (!spec->isValidValue()) {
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
