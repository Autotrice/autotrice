// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DAMAGE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DAMAGE_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of the damage replacement keys read by `effect_support_damage.cpp`.
struct EffectSupportDamageSpec
{
    QStringList activeZones;
    bool preventionEffect = false;

    static EffectSupportDamageSpec parse(const ScriptAbility &ability)
    {
        EffectSupportDamageSpec spec;
        spec.activeZones = splitTrimmed(ability.param(QStringLiteral("ActiveZones")), QLatin1Char(','));
        spec.preventionEffect = ability.param(QStringLiteral("PreventionEffect")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const EffectSupportDamageSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportDamageSpec>(ability, &EffectSupportDamageSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DAMAGE_SPEC_H
