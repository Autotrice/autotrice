// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ANIMATE_EFFECT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ANIMATE_EFFECT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Cached raw and literal-parsed P/T expressions for `Animate` / `AnimateAll` links, complementing
/// `rules::AnimateSpec` so `animate_handler.cpp` evaluates dynamic expressions without a pass-through
/// `link_specs/` wrapper.
struct AnimateEffectSpec
{
    QString powerRaw;
    QString toughnessRaw;
    std::optional<int> fixedPower;
    std::optional<int> fixedToughness;

    static AnimateEffectSpec parse(const ScriptAbility &ability)
    {
        AnimateEffectSpec spec;
        spec.powerRaw = ability.param(QStringLiteral("Power"));
        spec.toughnessRaw = ability.param(QStringLiteral("Toughness"));
        bool ok = false;
        const int p = spec.powerRaw.trimmed().toInt(&ok);
        if (ok) {
            spec.fixedPower = p;
        }
        ok = false;
        const int t = spec.toughnessRaw.trimmed().toInt(&ok);
        if (ok) {
            spec.fixedToughness = t;
        }
        return spec;
    }

    static std::shared_ptr<const AnimateEffectSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<AnimateEffectSpec>(ability, &AnimateEffectSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ANIMATE_EFFECT_SPEC_H
