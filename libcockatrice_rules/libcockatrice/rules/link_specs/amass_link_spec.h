// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_AMASS_LINK_SPEC_H
#define COCKATRICE_RULES_AMASS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the amass code reads from a link. Each has its absent-param default: an empty string, or false.
class AmassLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString rememberAmass(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAmass"), fallback);
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_AMASS_LINK_SPEC_H
