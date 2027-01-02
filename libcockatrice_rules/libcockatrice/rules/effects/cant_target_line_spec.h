// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CANT_TARGET_LINK_PARSED_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CANT_TARGET_LINK_PARSED_SPEC_H

#include "../card_script.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed `ValidTgts$` view for `SourceCanOnlyTarget` inspection in `server_cant_target.cpp`.
struct CantTargetLineSpec
{
    bool hasValidTgts = false;
    QString validTgtsRaw;
    TargetSpec validTgts;

    static CantTargetLineSpec parse(const ScriptAbility &ability)
    {
        CantTargetLineSpec spec;
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        if (spec.hasValidTgts) {
            spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
            spec.validTgts = TargetSpec::parse(spec.validTgtsRaw);
        }
        return spec;
    }

    static std::shared_ptr<const CantTargetLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CantTargetLineSpec>(ability, &CantTargetLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CANT_TARGET_LINK_PARSED_SPEC_H
