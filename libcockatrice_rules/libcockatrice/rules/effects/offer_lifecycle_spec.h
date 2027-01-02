// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_OFFER_LIFECYCLE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_OFFER_LIFECYCLE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed trigger-line fields inspected by `effect_support_offer_lifecycle.cpp`.
struct OfferLifecycleSpec
{
    bool hasActivationLimit = false;
    bool hasGameActivationLimit = false;
    bool hasResolvedLimit = false;
    bool hasStatic = false;
    bool hasOptionalDecider = false;
    QString destination;
    QString execute;

    [[nodiscard]] bool hasAnyLimit() const
    {
        return hasActivationLimit || hasGameActivationLimit || hasResolvedLimit;
    }

    static OfferLifecycleSpec parse(const ScriptAbility &ability)
    {
        OfferLifecycleSpec spec;
        spec.hasActivationLimit = ability.has(QStringLiteral("ActivationLimit"));
        spec.hasGameActivationLimit = ability.has(QStringLiteral("GameActivationLimit"));
        spec.hasResolvedLimit = ability.has(QStringLiteral("ResolvedLimit"));
        spec.hasStatic = ability.has(QStringLiteral("Static"));
        spec.hasOptionalDecider = ability.has(QStringLiteral("OptionalDecider"));
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        return spec;
    }

    static std::shared_ptr<const OfferLifecycleSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<OfferLifecycleSpec>(ability, &OfferLifecycleSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_OFFER_LIFECYCLE_SPEC_H
