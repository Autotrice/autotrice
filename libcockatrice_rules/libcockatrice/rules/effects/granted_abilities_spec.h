// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_GRANTED_ABILITIES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_GRANTED_ABILITIES_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a script line read by `server_granted_abilities.cpp`.
struct GrantedAbilitiesSpec
{
    bool hasAddAbility = false;
    bool hasAddReplacementEffect = false;
    bool hasAddReplacementEffects = false;
    bool hasAddStaticAbility = false;
    bool hasAddTrigger = false;
    bool hasAffectedDefined = false;
    bool hasEffectZone = false;
    bool hasGainsAbilitiesOf = false;
    bool hasGainsAbilitiesOfDefined = false;
    bool hasGainsTriggerAbsOf = false;
    bool hasRemoveAllAbilities = false;
    bool hasRemoveKeyword = false;
    bool hasStation = false;
    QString station;
    int stationThreshold = 0;
    bool hasTopCardOfLibraryIs = false;

    [[nodiscard]] bool grantsStaticOrReplacement() const
    {
        return hasAddStaticAbility || hasAddReplacementEffect || hasAddReplacementEffects;
    }

    [[nodiscard]] bool grantsGainedAbilities() const
    {
        return hasGainsAbilitiesOf || hasGainsAbilitiesOfDefined || hasGainsTriggerAbsOf;
    }

    /// Cheap uncached check for hot loops (`ContinuousWalk::forEach`).
    [[nodiscard]] static bool hasTopCardOfLibraryIsKey(const ScriptAbility &ability)
    {
        return ability.has(QStringLiteral("TopCardOfLibraryIs"));
    }

    static GrantedAbilitiesSpec parse(const ScriptAbility &ability)
    {
        GrantedAbilitiesSpec spec;
        spec.hasAddAbility = ability.has(QStringLiteral("AddAbility"));
        spec.hasAddReplacementEffect = ability.has(QStringLiteral("AddReplacementEffect"));
        spec.hasAddReplacementEffects = ability.has(QStringLiteral("AddReplacementEffects"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.hasAddTrigger = ability.has(QStringLiteral("AddTrigger"));
        spec.hasAffectedDefined = ability.has(QStringLiteral("AffectedDefined"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasGainsAbilitiesOf = ability.has(QStringLiteral("GainsAbilitiesOf"));
        spec.hasGainsAbilitiesOfDefined = ability.has(QStringLiteral("GainsAbilitiesOfDefined"));
        spec.hasGainsTriggerAbsOf = ability.has(QStringLiteral("GainsTriggerAbsOf"));
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        spec.hasRemoveKeyword = ability.has(QStringLiteral("RemoveKeyword"));
        spec.hasStation = ability.has(QStringLiteral("Station"));
        spec.station = ability.param(QStringLiteral("Station")).trimmed();
        spec.stationThreshold = spec.station.toInt();
        spec.hasTopCardOfLibraryIs = ability.has(QStringLiteral("TopCardOfLibraryIs"));
        return spec;
    }

    static std::shared_ptr<const GrantedAbilitiesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<GrantedAbilitiesSpec>(ability, &GrantedAbilitiesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_GRANTED_ABILITIES_SPEC_H
