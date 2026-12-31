// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_REPLACEMENT_GATES_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_REPLACEMENT_GATES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support replacement gates code reads from a link. Each has its absent-param default: an empty
/// string, or false.
class EffectSupportReplacementGatesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString allCounterTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllCounterTypes"), fallback);
    }

    [[nodiscard]] bool hasChoices() const
    {
        return link.has(QStringLiteral("Choices"));
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] QString alwaysReplace(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AlwaysReplace"), fallback);
    }

    [[nodiscard]] QString prevent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Prevent"), fallback);
    }

    [[nodiscard]] QString preventionEffect(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PreventionEffect"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_REPLACEMENT_GATES_LINK_SPEC_H
