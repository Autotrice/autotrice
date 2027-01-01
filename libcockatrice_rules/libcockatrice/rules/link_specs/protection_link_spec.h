// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PROTECTION_LINK_SPEC_H
#define COCKATRICE_RULES_PROTECTION_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the protection code reads from a link. Each has its absent-param default: an empty string, or false.
class ProtectionLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString choser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choser"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] QString gains(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Gains"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PROTECTION_LINK_SPEC_H
