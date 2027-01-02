// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CAST_RESTRICTIONS_LINK_SPEC_H
#define COCKATRICE_RULES_CAST_RESTRICTIONS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the cast restrictions code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class CastRestrictionsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString opponentTurn(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OpponentTurn"), fallback);
    }

    [[nodiscard]] QString playerTurn(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PlayerTurn"), fallback);
    }

    [[nodiscard]] QString powerUp(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PowerUp"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CAST_RESTRICTIONS_LINK_SPEC_H
