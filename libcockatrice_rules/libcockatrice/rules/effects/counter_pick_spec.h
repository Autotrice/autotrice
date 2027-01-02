// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COUNTER_PICK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COUNTER_PICK_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `RemoveCounter` / `MoveCounter` / `AddOrRemoveCounter` link read by `counter_pick_handler.cpp`.
struct CounterPickSpec
{
    bool hasChoiceAmount = false;
    bool choiceOptional = false;
    QString choiceZone;
    bool hasChoices = false;
    QString choicesRaw;
    QString counterNum;
    QString counterTypeRaw;
    QString counterType;
    bool hasDefined = false;
    QString defined;
    bool hasDefinedPlayer = false;
    QString definedPlayer;
    bool eachExistingCounter = false;
    QString minChoiceAmount;
    bool nonZero = false;
    bool rememberAmount = false;
    bool rememberPut = false;
    bool rememberRemoved = false;
    bool rememberRemovedCards = false;
    bool hasSource = false;
    QString source;
    QString targetMax;
    QString targetMin;
    bool targetsWithSameController = false;
    bool upTo = false;
    bool hasValidDefined = false;
    QString validDefined;
    bool hasValidSource = false;
    QString validSource;
    bool hasValidTgts = false;
    QString validTgtsRaw;

    static CounterPickSpec parse(const ScriptAbility &ability)
    {
        CounterPickSpec spec;
        spec.hasChoiceAmount = ability.has(QStringLiteral("ChoiceAmount"));
        spec.choiceOptional = ability.param(QStringLiteral("ChoiceOptional")).trimmed() == QLatin1String("True");
        spec.choiceZone = ability.param(QStringLiteral("ChoiceZone"), QStringLiteral("Battlefield")).trimmed();
        spec.hasChoices = ability.has(QStringLiteral("Choices"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.counterNum = ability.param(QStringLiteral("CounterNum")).trimmed();
        spec.counterTypeRaw = ability.param(QStringLiteral("CounterType"));
        spec.counterType = spec.counterTypeRaw.trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();
        spec.eachExistingCounter =
            ability.param(QStringLiteral("EachExistingCounter")).trimmed() == QLatin1String("True");
        spec.minChoiceAmount = ability.param(QStringLiteral("MinChoiceAmount")).trimmed();
        spec.nonZero = ability.param(QStringLiteral("NonZero")).trimmed() == QLatin1String("True");
        spec.rememberAmount = ability.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True");
        spec.rememberPut = ability.param(QStringLiteral("RememberPut")).trimmed() == QLatin1String("True");
        spec.rememberRemoved = ability.param(QStringLiteral("RememberRemoved")).trimmed() == QLatin1String("True");
        spec.rememberRemovedCards =
            ability.param(QStringLiteral("RememberRemovedCards")).trimmed() == QLatin1String("True");
        spec.hasSource = ability.has(QStringLiteral("Source"));
        spec.source = ability.param(QStringLiteral("Source")).trimmed();
        spec.targetMax = ability.param(QStringLiteral("TargetMax"), QStringLiteral("1")).trimmed();
        spec.targetMin = ability.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed();
        spec.targetsWithSameController =
            ability.param(QStringLiteral("TargetsWithSameController")).trimmed() == QLatin1String("True");
        spec.upTo = ability.param(QStringLiteral("UpTo")).trimmed() == QLatin1String("True");
        spec.hasValidDefined = ability.has(QStringLiteral("ValidDefined"));
        spec.validDefined = ability.param(QStringLiteral("ValidDefined")).trimmed();
        spec.hasValidSource = ability.has(QStringLiteral("ValidSource"));
        spec.validSource = ability.param(QStringLiteral("ValidSource")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const CounterPickSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CounterPickSpec>(ability, &CounterPickSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COUNTER_PICK_SPEC_H
