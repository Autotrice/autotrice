// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COPY_PERMANENT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COPY_PERMANENT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `CopyPermanent` / trigger / sub-ability keys read by `copy_permanent_handler.cpp`.
struct CopyPermanentSpec
{
    bool imprintTokens = false;
    bool rememberTokens = false;
    QString execute;
    QString subAbility;

    static CopyPermanentSpec parse(const ScriptAbility &ability)
    {
        CopyPermanentSpec spec;
        spec.imprintTokens = ability.param(QStringLiteral("ImprintTokens")).trimmed() == QLatin1String("True");
        spec.rememberTokens = ability.param(QStringLiteral("RememberTokens")).trimmed() == QLatin1String("True");
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CopyPermanentSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CopyPermanentSpec>(ability, &CopyPermanentSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COPY_PERMANENT_SPEC_H
