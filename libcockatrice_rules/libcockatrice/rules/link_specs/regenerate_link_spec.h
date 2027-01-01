// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REGENERATE_LINK_SPEC_H
#define COCKATRICE_RULES_REGENERATE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the regenerate code reads from a link. Each has its absent-param default: an empty string, or false.
class RegenerateLinkSpec : public LinkSpec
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

    [[nodiscard]] QString regenerationAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RegenerationAbility"), fallback);
    }

    [[nodiscard]] bool hasRememberObjects() const
    {
        return link.has(QStringLiteral("RememberObjects"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_REGENERATE_LINK_SPEC_H
