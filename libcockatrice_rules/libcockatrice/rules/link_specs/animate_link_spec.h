// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ANIMATE_LINK_SPEC_H
#define COCKATRICE_RULES_ANIMATE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the animate code reads from a link. Each has its absent-param default: an empty string, or false.
class AnimateLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString power(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Power"), fallback);
    }

    [[nodiscard]] QString toughness(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Toughness"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ANIMATE_LINK_SPEC_H
