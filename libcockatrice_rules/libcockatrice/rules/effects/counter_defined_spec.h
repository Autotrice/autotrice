// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COUNTER_DEFINED_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COUNTER_DEFINED_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the counter-placement/removal keys read by `counter_defined_handler.cpp`.
struct CounterDefinedSpec
{
    bool hasAdapt = false;
    bool allCounterTypes = false;
    bool allCounters = false;
    bool hasBolster = false;
    bool hasChoiceAmount = false;
    bool choiceOptional = false;
    bool hasChoiceTitle = false;
    QString choiceTitle;
    bool hasChoices = false;
    QString choicesRaw;
    bool hasChooser = false;
    bool hasCounterNum = false;
    bool counterNumOk = false;
    int counterNum = 0;
    bool hasCounterNumPerDefined = false;
    QString counterNumPerDefinedRaw;
    QString counterTypeRaw;
    QString counterType;
    bool hasCounterType2 = false;
    QString counterType2;
    bool hasCounterTypePerDefined = false;
    bool counterTypePerDefined = false;
    bool hasCounterTypes = false;
    QString counterTypesRaw;
    QString counterTypes;
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    bool hasDividedAsYouChoose = false;
    bool dividedUpTo = false;
    bool hasEachExistingCounter = false;
    bool eachExistingCounter = false;
    bool hasEachFromSource = false;
    QString eachFromSource;
    bool forColor = false;
    bool hasMaxFromEffect = false;
    bool hasMinChoiceAmount = false;
    QString minChoiceAmount;
    bool hasMonstrosity = false;
    bool hasRandomType = false;
    bool hasRememberAmount = false;
    bool rememberAmount = false;
    bool hasRememberCards = false;
    bool rememberCards = false;
    bool hasRememberCostMana = false;
    bool rememberCostMana = false;
    bool hasRememberPut = false;
    bool rememberPut = false;
    bool hasRemovePhase = false;
    QString removePhase;
    bool hasSpecifyCounter = false;
    bool subtract = false;
    bool hasTriggeredCounterMap = false;
    QString typeListRaw;
    bool hasUpTo = false;
    QString validCardsRaw;
    bool hasValidCards2 = false;
    QString validCards2Raw;
    bool hasValidTgts = false;
    QString validTgtsRaw;
    QString validZone;

    [[nodiscard]] QString definedRawOr(const QString &fallback) const
    {
        return hasDefined ? definedRaw : fallback;
    }

    static CounterDefinedSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        CounterDefinedSpec spec;
        spec.hasAdapt = ability.has(QStringLiteral("Adapt"));
        spec.allCounterTypes = saysTrue(ability.param(QStringLiteral("AllCounterTypes")));
        spec.allCounters = saysTrue(ability.param(QStringLiteral("AllCounters")));
        spec.hasBolster = ability.has(QStringLiteral("Bolster"));
        spec.hasChoiceAmount = ability.has(QStringLiteral("ChoiceAmount"));
        spec.choiceOptional = saysTrue(ability.param(QStringLiteral("ChoiceOptional")));
        spec.hasChoiceTitle = ability.has(QStringLiteral("ChoiceTitle"));
        spec.choiceTitle = ability.param(QStringLiteral("ChoiceTitle")).trimmed();
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.hasChooser = ability.has(QStringLiteral("Chooser"));
        spec.hasCounterNum = ability.has(QStringLiteral("CounterNum"));
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed().toInt(&spec.counterNumOk);
        spec.hasCounterNumPerDefined = ability.has(QStringLiteral("CounterNumPerDefined"));
        spec.counterNumPerDefinedRaw = ability.param(QStringLiteral("CounterNumPerDefined"));
        spec.counterTypeRaw = ability.param(QStringLiteral("CounterType"));
        spec.counterType = spec.counterTypeRaw.trimmed();
        spec.hasCounterType2 = ability.has(QStringLiteral("CounterType2"));
        spec.counterType2 = ability.param(QStringLiteral("CounterType2")).trimmed();
        spec.hasCounterTypePerDefined = ability.has(QStringLiteral("CounterTypePerDefined"));
        spec.counterTypePerDefined = saysTrue(ability.param(QStringLiteral("CounterTypePerDefined")));
        spec.hasCounterTypes = ability.has(QStringLiteral("CounterTypes"));
        spec.counterTypesRaw = ability.param(QStringLiteral("CounterTypes"));
        spec.counterTypes = spec.counterTypesRaw.trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.hasDividedAsYouChoose = ability.has(QStringLiteral("DividedAsYouChoose"));
        spec.dividedUpTo = saysTrue(ability.param(QStringLiteral("DividedUpTo")));
        spec.hasEachExistingCounter = ability.has(QStringLiteral("EachExistingCounter"));
        spec.eachExistingCounter = saysTrue(ability.param(QStringLiteral("EachExistingCounter")));
        spec.hasEachFromSource = ability.has(QStringLiteral("EachFromSource"));
        spec.eachFromSource = ability.param(QStringLiteral("EachFromSource")).trimmed();
        spec.forColor = saysTrue(ability.param(QStringLiteral("ForColor")));
        spec.hasMaxFromEffect = ability.has(QStringLiteral("MaxFromEffect"));
        spec.hasMinChoiceAmount = ability.has(QStringLiteral("MinChoiceAmount"));
        spec.minChoiceAmount = ability.param(QStringLiteral("MinChoiceAmount")).trimmed();
        spec.hasMonstrosity = ability.has(QStringLiteral("Monstrosity"));
        spec.hasRandomType = ability.has(QStringLiteral("RandomType"));
        spec.hasRememberAmount = ability.has(QStringLiteral("RememberAmount"));
        spec.rememberAmount = saysTrue(ability.param(QStringLiteral("RememberAmount")));
        spec.hasRememberCards = ability.has(QStringLiteral("RememberCards"));
        spec.rememberCards = saysTrue(ability.param(QStringLiteral("RememberCards")));
        spec.hasRememberCostMana = ability.has(QStringLiteral("RememberCostMana"));
        spec.rememberCostMana = saysTrue(ability.param(QStringLiteral("RememberCostMana")));
        spec.hasRememberPut = ability.has(QStringLiteral("RememberPut"));
        spec.rememberPut = saysTrue(ability.param(QStringLiteral("RememberPut")));
        spec.hasRemovePhase = ability.has(QStringLiteral("RemovePhase"));
        spec.removePhase = ability.param(QStringLiteral("RemovePhase")).trimmed();
        spec.hasSpecifyCounter = ability.has(QStringLiteral("SpecifyCounter"));
        spec.subtract = saysTrue(ability.param(QStringLiteral("Subtract")));
        spec.hasTriggeredCounterMap = ability.has(QStringLiteral("TriggeredCounterMap"));
        spec.typeListRaw = ability.param(QStringLiteral("TypeList"));
        spec.hasUpTo = ability.has(QStringLiteral("UpTo"));
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        spec.hasValidCards2 = ability.has(QStringLiteral("ValidCards2"));
        spec.validCards2Raw = ability.param(QStringLiteral("ValidCards2"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        spec.validZone = ability.param(QStringLiteral("ValidZone")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CounterDefinedSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CounterDefinedSpec>(ability, &CounterDefinedSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COUNTER_DEFINED_SPEC_H
