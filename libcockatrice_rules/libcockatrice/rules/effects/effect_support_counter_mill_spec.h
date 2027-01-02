// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_COUNTER_MILL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_COUNTER_MILL_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the counter/mill replacement keys read by `effect_support_counter_mill.cpp`.
struct EffectSupportCounterMillSpec
{
    QString validPlayer;

    static EffectSupportCounterMillSpec parse(const ScriptAbility &ability)
    {
        EffectSupportCounterMillSpec spec;
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EffectSupportCounterMillSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportCounterMillSpec>(ability, &EffectSupportCounterMillSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_COUNTER_MILL_SPEC_H
