// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_OFFER_LIFECYCLE_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_OFFER_LIFECYCLE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support offer lifecycle code reads from a script line. Each has its absent-param default: an
/// empty string, or false.
class EffectSupportOfferLifecycleLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasActivationLimit() const
    {
        return link.has(QStringLiteral("ActivationLimit"));
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] bool hasGameActivationLimit() const
    {
        return link.has(QStringLiteral("GameActivationLimit"));
    }

    [[nodiscard]] bool hasOptionalDecider() const
    {
        return link.has(QStringLiteral("OptionalDecider"));
    }

    [[nodiscard]] bool hasResolvedLimit() const
    {
        return link.has(QStringLiteral("ResolvedLimit"));
    }

    [[nodiscard]] bool hasStatic() const
    {
        return link.has(QStringLiteral("Static"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_OFFER_LIFECYCLE_LINK_SPEC_H
