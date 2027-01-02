// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EVAL_CACHE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EVAL_CACHE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed presence flags on a script line read by `server_eval_cache.cpp`.
struct EvalCacheSpec
{
    bool hasAddColor = false;
    bool hasAddReplacementEffect = false;
    bool hasAddReplacementEffects = false;
    bool hasAddStaticAbility = false;
    bool hasAddTrigger = false;
    bool hasEffectZone = false;
    bool hasGainsAbilitiesOf = false;
    bool hasGainsAbilitiesOfDefined = false;
    bool hasGainsTriggerAbsOf = false;
    bool hasRemoveAllAbilities = false;
    bool hasRemoveKeyword = false;
    bool hasSetColor = false;
    bool hasSetName = false;
    bool hasStation = false;

    [[nodiscard]] bool grantsGainedAbilities() const
    {
        return hasGainsAbilitiesOf || hasGainsAbilitiesOfDefined || hasGainsTriggerAbsOf;
    }

    [[nodiscard]] bool grantsReplacement() const
    {
        return hasAddReplacementEffect || hasAddReplacementEffects;
    }

    [[nodiscard]] bool changesColor() const
    {
        return hasSetColor || hasAddColor;
    }

    static EvalCacheSpec parse(const ScriptAbility &ability)
    {
        EvalCacheSpec spec;
        spec.hasAddColor = ability.has(QStringLiteral("AddColor"));
        spec.hasAddReplacementEffect = ability.has(QStringLiteral("AddReplacementEffect"));
        spec.hasAddReplacementEffects = ability.has(QStringLiteral("AddReplacementEffects"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.hasAddTrigger = ability.has(QStringLiteral("AddTrigger"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasGainsAbilitiesOf = ability.has(QStringLiteral("GainsAbilitiesOf"));
        spec.hasGainsAbilitiesOfDefined = ability.has(QStringLiteral("GainsAbilitiesOfDefined"));
        spec.hasGainsTriggerAbsOf = ability.has(QStringLiteral("GainsTriggerAbsOf"));
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        spec.hasRemoveKeyword = ability.has(QStringLiteral("RemoveKeyword"));
        spec.hasSetColor = ability.has(QStringLiteral("SetColor"));
        spec.hasSetName = ability.has(QStringLiteral("SetName"));
        spec.hasStation = ability.has(QStringLiteral("Station"));
        return spec;
    }

    static std::shared_ptr<const EvalCacheSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EvalCacheSpec>(ability, &EvalCacheSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EVAL_CACHE_SPEC_H
