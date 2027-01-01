// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DEBUFF_LINK_SPEC_H
#define COCKATRICE_RULES_DEBUFF_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the debuff code reads from a link. Each has its absent-param default: an empty string, or false.
class DebuffLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString allSuffixKeywords(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllSuffixKeywords"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] QString keywords(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Keywords"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DEBUFF_LINK_SPEC_H
