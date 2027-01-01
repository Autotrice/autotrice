// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MULTIPLY_COUNTER_LINK_SPEC_H
#define COCKATRICE_RULES_MULTIPLY_COUNTER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the multiply counter code reads from a link. Each has its absent-param default: an empty string, or false.
class MultiplyCounterLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasMultiplier() const
    {
        return link.has(QStringLiteral("Multiplier"));
    }

    [[nodiscard]] QString multiplier(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Multiplier"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MULTIPLY_COUNTER_LINK_SPEC_H
