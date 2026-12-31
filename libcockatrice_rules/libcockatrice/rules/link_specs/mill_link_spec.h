// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MILL_LINK_SPEC_H
#define COCKATRICE_RULES_MILL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the mill code reads from a link. Each has its absent-param default: an empty string, or false.
class MillLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString imprint(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Imprint"), fallback);
    }

    [[nodiscard]] QString rememberMilled(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberMilled"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MILL_LINK_SPEC_H
