// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EXPLORE_LINK_SPEC_H
#define COCKATRICE_RULES_EXPLORE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the explore code reads from a link. Each has its absent-param default: an empty string, or false.
class ExploreLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasNum() const
    {
        return link.has(QStringLiteral("Num"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EXPLORE_LINK_SPEC_H
