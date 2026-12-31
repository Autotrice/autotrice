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

namespace rules
{

namespace
{

QStringList checkMultiplyCounter(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"CounterType", "Multiplier", "Defined",
                                          "ValidTgts",   "TargetMin",  "TargetMax"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("Multiplier"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("Multiplier")).trimmed().toInt(&ok);
        if (!ok || n < 1) {
            reasons.append(QStringLiteral("expr:MultiplyCounter.Multiplier"));
        }
    }
    if (ability.has(QStringLiteral("CounterType"))) {
        const QString kind = ability.param(QStringLiteral("CounterType")).trimmed();
        if (kind.isEmpty() || kind.contains(QLatin1Char(',')) || kind == QLatin1String("Any") ||
            kind == QLatin1String("All") || kind == QLatin1String("ExistingCounter")) {
            reasons.append(QStringLiteral("counter:MultiplyCounter.type"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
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
    // #2283: the handler reads card-valued Defined$ forms only (definedresolver::resolveCards); counters on a
    // Defined$ player stay manual.
    check.readsDefined = [](const ScriptAbility &, const QString &form) {
        return DefinedSpec::parse(form).isSupported();
    };
    registry.add(QStringLiteral("MultiplyCounter"), check);
}

} // namespace rules
