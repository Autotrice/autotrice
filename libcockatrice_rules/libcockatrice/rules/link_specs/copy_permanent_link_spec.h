// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COPY_PERMANENT_LINK_SPEC_H
#define COCKATRICE_RULES_COPY_PERMANENT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the copy permanent code reads from a link. Each has its absent-param default: an empty string, or false.
class CopyPermanentLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString imprintTokens(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintTokens"), fallback);
    }

    [[nodiscard]] QString rememberTokens(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTokens"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_COPY_PERMANENT_LINK_SPEC_H
