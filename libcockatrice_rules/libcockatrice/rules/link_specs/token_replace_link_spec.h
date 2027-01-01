// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TOKEN_REPLACE_LINK_SPEC_H
#define COCKATRICE_RULES_TOKEN_REPLACE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the token replace code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class TokenReplaceLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasValidPlayer() const
    {
        return link.has(QStringLiteral("ValidPlayer"));
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }

    [[nodiscard]] bool hasValidToken() const
    {
        return link.has(QStringLiteral("ValidToken"));
    }

    [[nodiscard]] QString validToken(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidToken"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TOKEN_REPLACE_LINK_SPEC_H
