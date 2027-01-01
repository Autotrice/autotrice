// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CONNIVE_LINK_SPEC_H
#define COCKATRICE_RULES_CONNIVE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the connive code reads from a link. Each has its absent-param default: an empty string, or false.
class ConniveLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString conniveLeft(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConniveLeft"), fallback);
    }

    [[nodiscard]] bool hasConniveNum() const
    {
        return link.has(QStringLiteral("ConniveNum"));
    }

    [[nodiscard]] QString conniveNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConniveNum"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CONNIVE_LINK_SPEC_H
