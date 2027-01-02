// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// MultiplyCounter ("double the number of each kind of counter on target permanent"): the support side. The resolve
// side is game/effects/multiply_counter_handler.cpp in the network library.
//
//  - `Multiplier$ N` (an integer, 2 when absent): each kind ends up with N times as many counters.
//  - `CounterType$ K`: only that kind is multiplied; absent means every kind the permanent has.
// The subject comes from an arrow or from Defined$ (Self when absent). Counters on players (`Defined$ You`) stay
// manual.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "multiply_counter_spec.h"

namespace rules
{

MultiplyCounterSpec MultiplyCounterSpec::parse(const ScriptAbility &ability)
{
    MultiplyCounterSpec spec;
    spec.hasMultiplier = ability.has(QStringLiteral("Multiplier"));
    if (spec.hasMultiplier) {
        bool ok = false;
        spec.multiplier = ability.param(QStringLiteral("Multiplier")).trimmed().toInt(&ok);
        spec.validMultiplier = ok && spec.multiplier >= 1;
    }
    spec.hasCounterType = ability.has(QStringLiteral("CounterType"));
    if (spec.hasCounterType) {
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.validCounterType = !spec.counterType.isEmpty() && !spec.counterType.contains(QLatin1Char(',')) &&
                                spec.counterType != QLatin1String("Any") && spec.counterType != QLatin1String("All") &&
                                spec.counterType != QLatin1String("ExistingCounter");
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.defined =
        DefinedSpec::parse(spec.hasDefined ? ability.param(QStringLiteral("Defined")) : QStringLiteral("Self"));
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    return spec;
}

std::shared_ptr<const MultiplyCounterSpec> MultiplyCounterSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<MultiplyCounterSpec>(link, &MultiplyCounterSpec::parse);
}

namespace
{

QStringList checkMultiplyCounter(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"CounterType", "Multiplier", "Defined",
                                          "ValidTgts",   "TargetMin",  "TargetMax"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const MultiplyCounterSpec> spec = MultiplyCounterSpec::cached(ability);
    if (spec->hasMultiplier && !spec->validMultiplier) {
        reasons.append(QStringLiteral("expr:MultiplyCounter.Multiplier"));
    }
    if (spec->hasCounterType && !spec->validCounterType) {
        reasons.append(QStringLiteral("counter:MultiplyCounter.type"));
    }
    if (spec->hasValidTgts && spec->validTgts.players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

} // namespace

void registerMultiplyCounterChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkMultiplyCounter);
    check.changesBoard = true;
    // The handler reads card-valued Defined$ forms only (definedresolver::resolveCards); counters on a
    // Defined$ player stay manual.
    check.readsDefined = [](const ScriptAbility &, const QString &form) {
        return DefinedSpec::parse(form).isSupported();
    };
    registry.add(QStringLiteral("MultiplyCounter"), check);
}

} // namespace rules
