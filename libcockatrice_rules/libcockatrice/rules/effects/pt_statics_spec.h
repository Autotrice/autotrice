// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PT_STATICS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PT_STATICS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <memory>

namespace rules
{

/// Parsed form of the P/T-static keys read by `server_pt_statics.cpp`.
struct PtStaticsSpec
{
    bool hasAddStaticAbility = false;
    bool hasEffectZone = false;
    bool hasStation = false;

    static PtStaticsSpec parse(const ScriptAbility &ability)
    {
        PtStaticsSpec spec;
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasStation = ability.has(QStringLiteral("Station"));
        return spec;
    }

    static std::shared_ptr<const PtStaticsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PtStaticsSpec>(ability, &PtStaticsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PT_STATICS_SPEC_H
