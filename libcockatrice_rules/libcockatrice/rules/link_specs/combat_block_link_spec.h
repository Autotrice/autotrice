// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMBAT_BLOCK_LINK_SPEC_H
#define COCKATRICE_RULES_COMBAT_BLOCK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the combat block code reads from a link. Each has its absent-param default: an empty string, or false.
class CombatBlockLinkSpec : public LinkSpec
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

    [[nodiscard]] bool hasDefinedAttacker() const
    {
        return link.has(QStringLiteral("DefinedAttacker"));
    }

    [[nodiscard]] QString definedAttacker(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedAttacker"), fallback);
    }

    [[nodiscard]] bool hasDefinedBlocker() const
    {
        return link.has(QStringLiteral("DefinedBlocker"));
    }

    [[nodiscard]] QString definedBlocker(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedBlocker"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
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

#endif // COCKATRICE_RULES_COMBAT_BLOCK_LINK_SPEC_H
