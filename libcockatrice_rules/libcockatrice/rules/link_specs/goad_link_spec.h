// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_GOAD_LINK_SPEC_H
#define COCKATRICE_RULES_GOAD_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the goad code reads from a link. Each has its absent-param default: an empty string, or false.
class GoadLinkSpec : public LinkSpec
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

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] QString noLonger(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoLonger"), fallback);
    }

    [[nodiscard]] QString rememberGoaded(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberGoaded"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_GOAD_LINK_SPEC_H
