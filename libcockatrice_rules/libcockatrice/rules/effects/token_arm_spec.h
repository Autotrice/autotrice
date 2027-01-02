// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TOKEN_ARM_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TOKEN_ARM_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed arm-level flag for `Token` links read by `token_arm.cpp`.
struct TokenArmSpec
{
    QString imprintTokensRaw;
    bool imprintTokens = false;

    static TokenArmSpec parse(const ScriptAbility &ability)
    {
        TokenArmSpec spec;
        spec.imprintTokensRaw = ability.param(QStringLiteral("ImprintTokens")).trimmed();
        spec.imprintTokens = spec.imprintTokensRaw == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const TokenArmSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<TokenArmSpec>(ability, &TokenArmSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TOKEN_ARM_SPEC_H
