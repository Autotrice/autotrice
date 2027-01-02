// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// TimeTravel: the support side. The resolve side is game/effects/time_travel_handler.cpp in the network library.

#include "../check_context.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "time_travel_spec.h"

namespace rules
{

TimeTravelSpec TimeTravelSpec::parse(const ScriptAbility &ability)
{
    TimeTravelSpec spec;
    spec.hasAmount = ability.has(QStringLiteral("Amount"));
    if (spec.hasAmount) {
        spec.amountRaw = ability.param(QStringLiteral("Amount"));
        bool ok = false;
        spec.passes = spec.amountRaw.trimmed().toInt(&ok);
        spec.validAmount = ok && spec.passes >= 1 && spec.passes <= kMaxPasses;
    }
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    return spec;
}

std::shared_ptr<const TimeTravelSpec> TimeTravelSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<TimeTravelSpec>(link, &TimeTravelSpec::parse);
}

namespace
{

/// `DB$ TimeTravel` lets the caster answer for each suspended card they own and each permanent they control with a
/// time counter. `Amount$ N` repeats that pass N times ("time travel three times"); only a positive literal is read,
/// since the server plans each pass. A target or anything else keeps the link manual.
QStringList checkTimeTravel(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Amount"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const TimeTravelSpec> spec = TimeTravelSpec::cached(ability);
    if (spec->hasAmount && !spec->validAmount) {
        reasons.append(QStringLiteral("param:TimeTravel.Amount"));
    }
    if (spec->hasValidTgts) {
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
