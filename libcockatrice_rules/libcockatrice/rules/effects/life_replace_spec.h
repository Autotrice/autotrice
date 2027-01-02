// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LIFE_REPLACE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LIFE_REPLACE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the life-replacement keys read by `life_replace.h`.
struct LifeReplaceSpec
{
    QString validPlayer;

    static LifeReplaceSpec parse(const ScriptAbility &ability)
    {
        LifeReplaceSpec spec;
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const LifeReplaceSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LifeReplaceSpec>(ability, &LifeReplaceSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LIFE_REPLACE_SPEC_H
