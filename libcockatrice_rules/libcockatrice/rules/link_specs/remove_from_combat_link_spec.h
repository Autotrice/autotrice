// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REMOVE_FROM_COMBAT_LINK_SPEC_H
#define COCKATRICE_RULES_REMOVE_FROM_COMBAT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the remove from combat code reads from a link. Each has its absent-param default: an empty string, or
/// false.
class RemoveFromCombatLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString rememberRemovedFromCombat(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRemovedFromCombat"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] QString unblockCreaturesBlockedOnlyBy(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UnblockCreaturesBlockedOnlyBy"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_REMOVE_FROM_COMBAT_LINK_SPEC_H
