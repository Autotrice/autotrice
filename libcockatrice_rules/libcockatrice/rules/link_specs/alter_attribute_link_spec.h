// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ALTER_ATTRIBUTE_LINK_SPEC_H
#define COCKATRICE_RULES_ALTER_ATTRIBUTE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the alter attribute code reads from a link. Each has its absent-param default: an empty string, or false.
class AlterAttributeLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasActivate() const
    {
        return link.has(QStringLiteral("Activate"));
    }

    [[nodiscard]] QString activate(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Activate"), fallback);
    }

    [[nodiscard]] QString attributes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Attributes"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString rememberAltered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAltered"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ALTER_ATTRIBUTE_LINK_SPEC_H
