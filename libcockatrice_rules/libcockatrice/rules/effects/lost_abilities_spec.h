// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LOST_ABILITIES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LOST_ABILITIES_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed static-line presence and affected-defined fields read by `server_lost_abilities.cpp`.
struct LostAbilitiesSpec
{
    bool hasAddKeyword = false;
    bool hasAddStaticAbility = false;
    bool hasAffectedZone = false;
    bool hasEffectZone = false;
    bool hasRemoveAllAbilities = false;
    QString affectedDefined;

    [[nodiscard]] bool grantsKeywordOrStatic() const
    {
        return hasAddKeyword || hasAddStaticAbility;
    }

    static LostAbilitiesSpec parse(const ScriptAbility &ability)
    {
        LostAbilitiesSpec spec;
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.hasAffectedZone = ability.has(QStringLiteral("AffectedZone"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasRemoveAllAbilities = ability.has(QStringLiteral("RemoveAllAbilities"));
        spec.affectedDefined = ability.param(QStringLiteral("AffectedDefined")).trimmed();
        return spec;
    }

    static std::shared_ptr<const LostAbilitiesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LostAbilitiesSpec>(ability, &LostAbilitiesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LOST_ABILITIES_SPEC_H
