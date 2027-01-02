// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_REPLACEMENT_GATES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_REPLACEMENT_GATES_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the replacement-gate keys read by `effect_support_replacement_gates.cpp`.
struct EffectSupportReplacementGatesSpec
{
    bool allCounterTypes = false;
    bool hasChoices = false;
    QString counterType;
    bool alwaysReplace = false;
    bool prevent = false;
    bool preventionEffect = false;

    static EffectSupportReplacementGatesSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        EffectSupportReplacementGatesSpec spec;
        spec.allCounterTypes = saysTrue(ability.param(QStringLiteral("AllCounterTypes")));
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.alwaysReplace = saysTrue(ability.param(QStringLiteral("AlwaysReplace")));
        spec.prevent = saysTrue(ability.param(QStringLiteral("Prevent")));
        spec.preventionEffect = saysTrue(ability.param(QStringLiteral("PreventionEffect")));
        return spec;
    }

    static std::shared_ptr<const EffectSupportReplacementGatesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportReplacementGatesSpec>(ability,
                                                                         &EffectSupportReplacementGatesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_REPLACEMENT_GATES_SPEC_H
