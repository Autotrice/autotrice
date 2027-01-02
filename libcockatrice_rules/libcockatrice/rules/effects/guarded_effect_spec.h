// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_GUARDED_EFFECT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_GUARDED_EFFECT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the guarded-effect link keys read by `guarded_effect.h` and `link_expand.cpp`.
struct GuardedEffectSpec
{
    bool hasChangeNum = false;
    bool hasChangeType = false;
    QString chooseFromList;
    bool hasChooser = false;
    bool clearImprinted = false;
    bool clearRemembered = false;
    bool hasConditionCheckSVar = false;
    QString conditionCheckSVarRaw;
    QString conditionCheckSVar;
    QString conditionDefined;
    QString conditionPresent;
    QString conditionSVarCompareRaw;
    bool copyFromChosenName = false;
    QString counterNum;
    QString counterType;
    bool hasDefined = false;
    QString defined;
    QString destination;
    bool hasHidden = false;
    bool mandatory = false;
    QString mode;
    bool numDmgIsInt = false;
    bool hasOptional = false;
    bool hasOrOtherConditionSVarCompare = false;
    QString orOtherConditionSVarCompareRaw;
    QString origin;
    bool randomOrder = false;
    bool hasRememberRemoved = false;
    bool rememberSacrificed = false;
    bool shuffle = false;
    bool hasUnlessCost = false;
    bool hasValidTgts = false;

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static GuardedEffectSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        GuardedEffectSpec spec;
        spec.hasChangeNum = ability.has(QStringLiteral("ChangeNum"));
        spec.hasChangeType = ability.has(QStringLiteral("ChangeType"));
        spec.chooseFromList = ability.param(QStringLiteral("ChooseFromList")).trimmed();
        spec.hasChooser = ability.has(QStringLiteral("Chooser"));
        spec.clearImprinted = saysTrue(ability.param(QStringLiteral("ClearImprinted")));
        spec.clearRemembered = saysTrue(ability.param(QStringLiteral("ClearRemembered")));
        spec.hasConditionCheckSVar = ability.has(QStringLiteral("ConditionCheckSVar"));
        spec.conditionCheckSVarRaw = ability.param(QStringLiteral("ConditionCheckSVar"));
        spec.conditionCheckSVar = spec.conditionCheckSVarRaw.trimmed();
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.conditionPresent = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        spec.conditionSVarCompareRaw = ability.param(QStringLiteral("ConditionSVarCompare"));
        spec.copyFromChosenName = saysTrue(ability.param(QStringLiteral("CopyFromChosenName")));
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed();
        spec.counterType = ability.param(QStringLiteral("CounterType")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.hasHidden = ability.has(QStringLiteral("Hidden"));
        spec.mandatory = saysTrue(ability.param(QStringLiteral("Mandatory")));
        spec.mode = ability.param(QStringLiteral("Mode")).trimmed();
        ability.param(QStringLiteral("NumDmg")).trimmed().toInt(&spec.numDmgIsInt);
        spec.hasOptional = ability.has(QStringLiteral("Optional"));
        spec.hasOrOtherConditionSVarCompare = ability.has(QStringLiteral("OrOtherConditionSVarCompare"));
        spec.orOtherConditionSVarCompareRaw = ability.param(QStringLiteral("OrOtherConditionSVarCompare"));
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.randomOrder = saysTrue(ability.param(QStringLiteral("RandomOrder")));
        spec.hasRememberRemoved = ability.has(QStringLiteral("RememberRemoved"));
        spec.rememberSacrificed = saysTrue(ability.param(QStringLiteral("RememberSacrificed")));
        spec.shuffle = saysTrue(ability.param(QStringLiteral("Shuffle")));
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const GuardedEffectSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<GuardedEffectSpec>(ability, &GuardedEffectSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_GUARDED_EFFECT_SPEC_H
