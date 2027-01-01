// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MUST_BLOCK_LINK_SPEC_H
#define COCKATRICE_RULES_MUST_BLOCK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the must block code reads from a link. Each has its absent-param default: an empty string, or false.
class MustBlockLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString blockAllDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("BlockAllDefined"), fallback);
    }

    [[nodiscard]] bool hasChoices() const
    {
        return link.has(QStringLiteral("Choices"));
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString chooser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Chooser"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString definedAttacker(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedAttacker"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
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

#endif // COCKATRICE_RULES_MUST_BLOCK_LINK_SPEC_H
