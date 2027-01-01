// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_SECRET_NUMBER_LINK_SPEC_H
#define COCKATRICE_RULES_SECRET_NUMBER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the secret number code reads from a link. Each has its absent-param default: an empty string, or false.
class SecretNumberLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString listTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ListTitle"), fallback);
    }

    [[nodiscard]] QString rememberHighest(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberHighest"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_SECRET_NUMBER_LINK_SPEC_H
