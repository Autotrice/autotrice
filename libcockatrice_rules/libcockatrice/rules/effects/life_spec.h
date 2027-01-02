// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LIFE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LIFE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the life-change link keys read by `life_handler.cpp`.
struct LifeSpec
{
    QString choicePrompt;
    bool hasDefined = false;
    QString defined;
    bool forgetOtherTargets = false;
    QString lifeAmount;
    QString mode;
    bool hasRedistribute = false;
    bool rememberDifference = false;
    bool rememberOwnLoss = false;
    bool rememberTargets = false;
    QString targetMax;

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? defined : fallback;
    }

    static LifeSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        LifeSpec spec;
        spec.choicePrompt = ability.param(QStringLiteral("ChoicePrompt")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.forgetOtherTargets = saysTrue(ability.param(QStringLiteral("ForgetOtherTargets")));
        spec.lifeAmount = ability.param(QStringLiteral("LifeAmount")).trimmed();
        spec.mode = ability.param(QStringLiteral("Mode")).trimmed();
        spec.hasRedistribute = ability.has(QStringLiteral("Redistribute"));
        spec.rememberDifference = saysTrue(ability.param(QStringLiteral("RememberDifference")));
        spec.rememberOwnLoss = saysTrue(ability.param(QStringLiteral("RememberOwnLoss")));
        spec.rememberTargets = saysTrue(ability.param(QStringLiteral("RememberTargets")));
        spec.targetMax = ability.param(QStringLiteral("TargetMax")).trimmed();
        return spec;
    }

    static std::shared_ptr<const LifeSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LifeSpec>(ability, &LifeSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LIFE_SPEC_H
