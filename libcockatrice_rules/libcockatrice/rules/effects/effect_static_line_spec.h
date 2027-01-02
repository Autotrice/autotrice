// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_STATIC_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_STATIC_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `Effect` / `DelayedTrigger` link keys read by `effect_static.cpp` and
/// `effect_static_handler.cpp`.
struct EffectStaticLineSpec
{
    bool hasAbilities = false;
    QString abilitiesRaw;
    bool hasAtEOT = false;
    QString atEOT;
    bool hasBoon = false;
    QString boon;
    QString conditionCompare;
    QString conditionDefined;
    bool hasConditionPresent = false;
    QString conditionPresent;
    QString conditionZone;
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    bool hasDelayedTriggerDefinedPlayer = false;
    QString delayedTriggerDefinedPlayer;
    QString destination;
    bool hasDuration = false;
    QString duration;
    bool hasEffectOwner = false;
    QString effectOwner;
    QString execute;
    bool hasExileOnLost = false;
    QString exileOnLost;
    bool hasExileOnMoved = false;
    QString exileOnMovedRaw;
    QString exileOnMoved;
    bool hasForgetCounter = false;
    QString forgetCounter;
    bool hasForgetOnCast = false;
    QString forgetOnCast;
    bool hasForgetOnMoved = false;
    QString forgetOnMovedRaw;
    QString forgetOnMoved;
    bool hasForgetOnPhasedIn = false;
    bool forgetOnPhasedIn = false;
    bool hasImprintCards = false;
    QString imprintCards;
    bool hasImprintOnHost = false;
    bool imprintOnHost = false;
    QString kw;
    QString mode;
    QString name;
    bool hasOptionalDecider = false;
    QString optionalDecider;
    QString origin;
    QString pumpZone;
    bool hasRememberNumber = false;
    bool hasRememberObjects = false;
    QString rememberObjectsRaw;
    QString rememberObjects;
    bool hasReplacementEffects = false;
    QString replacementEffectsRaw;
    QString replacementEffects;
    bool hasSetChosenNumber = false;
    QString setChosenNumber;
    bool hasStackable = false;
    QString stackable;
    bool hasStaticAbilities = false;
    QString staticAbilitiesRaw;
    QString staticAbilities;
    QString subAbility;
    bool hasTargetMax = false;
    bool hasTargetMin = false;
    QString targetMin;
    bool hasTgtZone = false;
    QString tgtZone;
    bool hasTriggers = false;
    QString triggersRaw;
    bool hasValidActivatingPlayer = false;
    QString validCard;
    QString validCards;
    bool hasValidTgts = false;
    QString validTgtsRaw;
    bool hasStartsOnTurnOf = false;
    QString startsOnTurnOfRaw;

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static EffectStaticLineSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        EffectStaticLineSpec spec;
        spec.hasAbilities = ability.has(QStringLiteral("Abilities"));
        spec.abilitiesRaw = ability.param(QStringLiteral("Abilities"));
        spec.hasAtEOT = ability.has(QStringLiteral("AtEOT"));
        spec.atEOT = ability.param(QStringLiteral("AtEOT")).trimmed();
        spec.hasBoon = ability.has(QStringLiteral("Boon"));
        spec.boon = ability.param(QStringLiteral("Boon")).trimmed();
        spec.conditionCompare = ability.param(QStringLiteral("ConditionCompare")).trimmed();
        spec.conditionDefined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        spec.hasConditionPresent = ability.has(QStringLiteral("ConditionPresent"));
        spec.conditionPresent = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        spec.conditionZone = ability.param(QStringLiteral("ConditionZone")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.hasDelayedTriggerDefinedPlayer = ability.has(QStringLiteral("DelayedTriggerDefinedPlayer"));
        spec.delayedTriggerDefinedPlayer = ability.param(QStringLiteral("DelayedTriggerDefinedPlayer")).trimmed();
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.hasDuration = ability.has(QStringLiteral("Duration"));
        spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
        spec.hasEffectOwner = ability.has(QStringLiteral("EffectOwner"));
        spec.effectOwner = ability.param(QStringLiteral("EffectOwner")).trimmed();
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.hasExileOnLost = ability.has(QStringLiteral("ExileOnLost"));
        spec.exileOnLost = ability.param(QStringLiteral("ExileOnLost")).trimmed();
        spec.hasExileOnMoved = ability.has(QStringLiteral("ExileOnMoved"));
        spec.exileOnMovedRaw = ability.param(QStringLiteral("ExileOnMoved"));
        spec.exileOnMoved = spec.exileOnMovedRaw.trimmed();
        spec.hasForgetCounter = ability.has(QStringLiteral("ForgetCounter"));
        spec.forgetCounter = ability.param(QStringLiteral("ForgetCounter")).trimmed();
        spec.hasForgetOnCast = ability.has(QStringLiteral("ForgetOnCast"));
        spec.forgetOnCast = ability.param(QStringLiteral("ForgetOnCast")).trimmed();
        spec.hasForgetOnMoved = ability.has(QStringLiteral("ForgetOnMoved"));
        spec.forgetOnMovedRaw = ability.param(QStringLiteral("ForgetOnMoved"));
        spec.forgetOnMoved = spec.forgetOnMovedRaw.trimmed();
        spec.hasForgetOnPhasedIn = ability.has(QStringLiteral("ForgetOnPhasedIn"));
        spec.forgetOnPhasedIn = saysTrue(ability.param(QStringLiteral("ForgetOnPhasedIn")));
        spec.hasImprintCards = ability.has(QStringLiteral("ImprintCards"));
        spec.imprintCards = ability.param(QStringLiteral("ImprintCards")).trimmed();
        spec.hasImprintOnHost = ability.has(QStringLiteral("ImprintOnHost"));
        spec.imprintOnHost = saysTrue(ability.param(QStringLiteral("ImprintOnHost")));
        spec.kw = ability.param(QStringLiteral("KW")).trimmed();
        spec.mode = ability.param(QStringLiteral("Mode")).trimmed();
        spec.name = ability.param(QStringLiteral("Name")).trimmed();
        spec.hasOptionalDecider = ability.has(QStringLiteral("OptionalDecider"));
        spec.optionalDecider = ability.param(QStringLiteral("OptionalDecider")).trimmed();
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.pumpZone = ability.param(QStringLiteral("PumpZone")).trimmed();
        spec.hasRememberNumber = ability.has(QStringLiteral("RememberNumber"));
        spec.hasRememberObjects = ability.has(QStringLiteral("RememberObjects"));
        spec.rememberObjectsRaw = ability.param(QStringLiteral("RememberObjects"));
        spec.rememberObjects = spec.rememberObjectsRaw.trimmed();
        spec.hasReplacementEffects = ability.has(QStringLiteral("ReplacementEffects"));
        spec.replacementEffectsRaw = ability.param(QStringLiteral("ReplacementEffects"));
        spec.replacementEffects = spec.replacementEffectsRaw.trimmed();
        spec.hasSetChosenNumber = ability.has(QStringLiteral("SetChosenNumber"));
        spec.setChosenNumber = ability.param(QStringLiteral("SetChosenNumber")).trimmed();
        spec.hasStackable = ability.has(QStringLiteral("Stackable"));
        spec.stackable = ability.param(QStringLiteral("Stackable")).trimmed();
        spec.hasStaticAbilities = ability.has(QStringLiteral("StaticAbilities"));
        spec.staticAbilitiesRaw = ability.param(QStringLiteral("StaticAbilities"));
        spec.staticAbilities = spec.staticAbilitiesRaw.trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasTargetMax = ability.has(QStringLiteral("TargetMax"));
        spec.hasTargetMin = ability.has(QStringLiteral("TargetMin"));
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
        spec.tgtZone = ability.param(QStringLiteral("TgtZone")).trimmed();
        spec.hasTriggers = ability.has(QStringLiteral("Triggers"));
        spec.triggersRaw = ability.param(QStringLiteral("Triggers"));
        spec.hasValidActivatingPlayer = ability.has(QStringLiteral("ValidActivatingPlayer"));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        spec.validCards = ability.param(QStringLiteral("ValidCards")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        spec.hasStartsOnTurnOf = ability.has(QStringLiteral("__StartsOnTurnOf"));
        spec.startsOnTurnOfRaw = ability.param(QStringLiteral("__StartsOnTurnOf"));
        return spec;
    }

    static std::shared_ptr<const EffectStaticLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectStaticLineSpec>(ability, &EffectStaticLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_STATIC_LINE_SPEC_H
