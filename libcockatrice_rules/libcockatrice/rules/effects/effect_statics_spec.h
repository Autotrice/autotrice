// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_STATICS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_STATICS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed display and grant-presence fields for active effect statics, replacements, and triggers
/// read by `server_effect_statics.cpp`.
struct EffectStaticsSpec
{
    bool hasAddReplacementEffect = false;
    bool hasAddReplacementEffects = false;
    QString description;
    QString triggerDescription;

    [[nodiscard]] bool grantsReplacement() const
    {
        return hasAddReplacementEffect || hasAddReplacementEffects;
    }

    static EffectStaticsSpec parse(const ScriptAbility &ability)
    {
        EffectStaticsSpec spec;
        spec.hasAddReplacementEffect = ability.has(QStringLiteral("AddReplacementEffect"));
        spec.hasAddReplacementEffects = ability.has(QStringLiteral("AddReplacementEffects"));
        spec.description = ability.param(QStringLiteral("Description")).trimmed();
        spec.triggerDescription = ability.param(QStringLiteral("TriggerDescription")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EffectStaticsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectStaticsSpec>(ability, &EffectStaticsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_STATICS_SPEC_H
