// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LINK_CONDITION_GATE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LINK_CONDITION_GATE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a link's condition-gate parameters read by `link_condition_gate.cpp`.
struct LinkConditionGateSpec
{
    QString conditionDefined;
    QString conditionNotPresentRaw;
    bool hasConditionPresent = false;
    QString conditionPresentRaw;
    QString conditionPresent2Raw;
    bool hasIsPresent = false;
    QString isPresentRaw;
    bool hasValidTgts = false;
    bool imprintRevealed = false;
    bool targetMinIsZero = false;

    [[nodiscard]] QString presenceRaw() const
    {
        return hasIsPresent ? isPresentRaw : (hasConditionPresent ? conditionPresentRaw : conditionNotPresentRaw);
    }

    static LinkConditionGateSpec parse(const ScriptAbility &ability)
    {
        LinkConditionGateSpec spec;
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.conditionNotPresentRaw = ability.param(QStringLiteral("ConditionNotPresent"));
        spec.hasConditionPresent = ability.has(QStringLiteral("ConditionPresent"));
        spec.conditionPresentRaw = ability.param(QStringLiteral("ConditionPresent"));
        spec.conditionPresent2Raw = ability.param(QStringLiteral("ConditionPresent2"));
        spec.hasIsPresent = ability.has(QStringLiteral("IsPresent"));
        spec.isPresentRaw = ability.param(QStringLiteral("IsPresent"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.imprintRevealed = ability.param(QStringLiteral("ImprintRevealed")).trimmed() == QLatin1String("True");
        spec.targetMinIsZero = ability.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0");
        return spec;
    }

    static std::shared_ptr<const LinkConditionGateSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LinkConditionGateSpec>(ability, &LinkConditionGateSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LINK_CONDITION_GATE_SPEC_H
