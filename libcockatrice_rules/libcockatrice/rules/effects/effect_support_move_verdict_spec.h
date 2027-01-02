// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_MOVE_VERDICT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_MOVE_VERDICT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <memory>

namespace rules
{

/// Parsed form of the move-verdict replacement keys read by `effect_support_move_verdict.cpp`.
struct EffectSupportMoveVerdictSpec
{
    bool hasRetiresEffect = false;

    static EffectSupportMoveVerdictSpec parse(const ScriptAbility &ability)
    {
        EffectSupportMoveVerdictSpec spec;
        spec.hasRetiresEffect = ability.has(QStringLiteral("RetiresEffect"));
        return spec;
    }

    static std::shared_ptr<const EffectSupportMoveVerdictSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportMoveVerdictSpec>(ability, &EffectSupportMoveVerdictSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_MOVE_VERDICT_SPEC_H
