// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RESOLVE_TARGETS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RESOLVE_TARGETS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the targeting link keys read by `resolve_targets.cpp`.
struct ResolveTargetsSpec
{
    QString defined;
    bool hasDividedAsYouChoose = false;
    QString rememberObjectsRaw;
    QString rememberObjects;
    QString spellDescription;
    QString stackDescription;
    bool targetMaxOk = false;
    int targetMax = 0;
    bool targetMinOk = false;
    int targetMin = 0;
    QString targetMinRaw;
    bool hasTargetType = false;
    QString targetTypeRaw;
    QString targetType;
    bool targetUnique = false;
    bool hasTargetValidTargeting = false;
    QString targetValidTargeting;
    bool targetsForEachPlayer = false;
    bool hasTargetsWithControllerProperty = false;
    QString targetsWithControllerPropertyRaw;
    bool hasTargetsWithDefinedController = false;
    QString targetsWithDefinedController;
    bool targetsWithDifferentControllers = false;
    bool targetsWithEqualToughness = false;
    bool targetsWithSameController = false;
    bool targetsWithSameCreatureType = false;
    bool targetsWithoutSameCreatureType = false;
    QString tgtPrompt;
    QString thisDefinedAndTgts;
    bool hasValidAfterStack = false;
    QString validAfterStackRaw;
    QString validTgts;
    bool canRepeatModes = false;
    QStringList choicesComma;
    QString execute;
    QString subAbilityRaw;
    QString validCard;
    bool hasValidTgts = false;

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static ResolveTargetsSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ResolveTargetsSpec spec;
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDividedAsYouChoose = ability.has(QStringLiteral("DividedAsYouChoose"));
        spec.rememberObjectsRaw = ability.param(QStringLiteral("RememberObjects"));
        spec.rememberObjects = spec.rememberObjectsRaw.trimmed();
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        spec.stackDescription = ability.param(QStringLiteral("StackDescription")).trimmed();
        spec.targetMax = ability.param(QStringLiteral("TargetMax")).trimmed().toInt(&spec.targetMaxOk);
        spec.targetMinRaw = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.targetMin =
            ability.param(QStringLiteral("TargetMin"), QStringLiteral("1")).trimmed().toInt(&spec.targetMinOk);
        spec.hasTargetType = ability.has(QStringLiteral("TargetType"));
        spec.targetTypeRaw = ability.param(QStringLiteral("TargetType"));
        spec.targetType = spec.targetTypeRaw.trimmed();
        spec.targetUnique = saysTrue(ability.param(QStringLiteral("TargetUnique")));
        spec.hasTargetValidTargeting = ability.has(QStringLiteral("TargetValidTargeting"));
        spec.targetValidTargeting = ability.param(QStringLiteral("TargetValidTargeting")).trimmed();
        spec.targetsForEachPlayer = saysTrue(ability.param(QStringLiteral("TargetsForEachPlayer")));
        spec.hasTargetsWithControllerProperty = ability.has(QStringLiteral("TargetsWithControllerProperty"));
        spec.targetsWithControllerPropertyRaw = ability.param(QStringLiteral("TargetsWithControllerProperty"));
        spec.hasTargetsWithDefinedController = ability.has(QStringLiteral("TargetsWithDefinedController"));
        spec.targetsWithDefinedController = ability.param(QStringLiteral("TargetsWithDefinedController")).trimmed();
        spec.targetsWithDifferentControllers =
            saysTrue(ability.param(QStringLiteral("TargetsWithDifferentControllers")));
        spec.targetsWithEqualToughness = saysTrue(ability.param(QStringLiteral("TargetsWithEqualToughness")));
        spec.targetsWithSameController = saysTrue(ability.param(QStringLiteral("TargetsWithSameController")));
        spec.targetsWithSameCreatureType = saysTrue(ability.param(QStringLiteral("TargetsWithSameCreatureType")));
        spec.targetsWithoutSameCreatureType = saysTrue(ability.param(QStringLiteral("TargetsWithoutSameCreatureType")));
        spec.tgtPrompt = ability.param(QStringLiteral("TgtPrompt")).trimmed();
        spec.thisDefinedAndTgts = ability.param(QStringLiteral("ThisDefinedAndTgts")).trimmed();
        spec.hasValidAfterStack = ability.has(QStringLiteral("ValidAfterStack"));
        spec.validAfterStackRaw = ability.param(QStringLiteral("ValidAfterStack"));
        spec.validTgts = ability.param(QStringLiteral("ValidTgts")).trimmed();
        spec.canRepeatModes = ability.param(QStringLiteral("CanRepeatModes"))
                                  .trimmed()
                                  .compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.choicesComma = ability.param(QStringLiteral("Choices")).split(QLatin1Char(','), Qt::SkipEmptyParts);
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.subAbilityRaw = ability.param(QStringLiteral("SubAbility"));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const ResolveTargetsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ResolveTargetsSpec>(ability, &ResolveTargetsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RESOLVE_TARGETS_SPEC_H
