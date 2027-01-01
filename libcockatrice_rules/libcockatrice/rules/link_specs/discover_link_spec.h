// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DISCOVER_LINK_SPEC_H
#define COCKATRICE_RULES_DISCOVER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the discover code reads from a link. Each has its absent-param default: an empty string, or false.
class DiscoverLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString rememberDiscovered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscovered"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DISCOVER_LINK_SPEC_H
