// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TOKEN_REPLACE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TOKEN_REPLACE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the token-replacement keys read by `token_replace.cpp`.
struct TokenReplaceSpec
{
    bool hasValidPlayer = false;
    QString validPlayer;
    bool hasValidToken = false;
    QString validToken;

    [[nodiscard]] QString validTokenOr(const QString &fallback) const
    {
        return hasValidToken ? validToken : fallback;
    }

    static TokenReplaceSpec parse(const ScriptAbility &ability)
    {
        TokenReplaceSpec spec;
        spec.hasValidPlayer = ability.has(QStringLiteral("ValidPlayer"));
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        spec.hasValidToken = ability.has(QStringLiteral("ValidToken"));
        spec.validToken = ability.param(QStringLiteral("ValidToken")).trimmed();
        return spec;
    }

    static std::shared_ptr<const TokenReplaceSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<TokenReplaceSpec>(ability, &TokenReplaceSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TOKEN_REPLACE_SPEC_H
