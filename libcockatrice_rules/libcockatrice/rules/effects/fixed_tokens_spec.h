// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_FIXED_TOKENS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_FIXED_TOKENS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a fixed-token link (`Investigate`, ...) read by `fixed_tokens_handler.cpp`.
struct FixedTokensSpec
{
    QString defined;
    bool rememberInvestigatingPlayers = false;

    static FixedTokensSpec parse(const ScriptAbility &ability)
    {
        FixedTokensSpec spec;
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.rememberInvestigatingPlayers =
            ability.param(QStringLiteral("RememberInvestigatingPlayers")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const FixedTokensSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<FixedTokensSpec>(ability, &FixedTokensSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_FIXED_TOKENS_SPEC_H
