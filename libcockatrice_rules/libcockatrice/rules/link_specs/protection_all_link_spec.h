// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PROTECTION_ALL_LINK_SPEC_H
#define COCKATRICE_RULES_PROTECTION_ALL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the protection all code reads from a link. Each has its absent-param default: an empty string, or false.
class ProtectionAllLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString gains(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Gains"), fallback);
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidPlayers() const
    {
        return link.has(QStringLiteral("ValidPlayers"));
    }

    [[nodiscard]] QString validPlayers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayers"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PROTECTION_ALL_LINK_SPEC_H
