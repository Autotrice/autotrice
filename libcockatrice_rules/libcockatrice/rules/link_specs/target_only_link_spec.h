// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TARGET_ONLY_LINK_SPEC_H
#define COCKATRICE_RULES_TARGET_ONLY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the target only code reads from a link. Each has its absent-param default: an empty string, or false.
class TargetOnlyLinkSpec : public LinkSpec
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

    [[nodiscard]] QString imprintCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintCards"), fallback);
    }

    [[nodiscard]] QString rememberObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberObjects"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString staticAbilities(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("staticAbilities"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TARGET_ONLY_LINK_SPEC_H
