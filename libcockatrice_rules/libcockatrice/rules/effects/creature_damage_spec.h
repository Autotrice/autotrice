// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CREATURE_DAMAGE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CREATURE_DAMAGE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed continuation key for regeneration follow-up links read by `creature_damage.cpp`.
struct CreatureDamageSpec
{
    QString subAbility;

    static CreatureDamageSpec parse(const ScriptAbility &ability)
    {
        CreatureDamageSpec spec;
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CreatureDamageSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CreatureDamageSpec>(ability, &CreatureDamageSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CREATURE_DAMAGE_SPEC_H
