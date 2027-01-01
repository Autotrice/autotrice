// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_FIGHT_LINK_SPEC_H
#define COCKATRICE_RULES_FIGHT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the fight code reads from a link. Each has its absent-param default: an empty string, or false.
class FightLinkSpec : public LinkSpec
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

    [[nodiscard]] QString excessSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVar"), fallback);
    }

    [[nodiscard]] QString excessSVarCondition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVarCondition"), fallback);
    }

    [[nodiscard]] QString replaceDyingDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplaceDyingDefined"), fallback);
    }

    [[nodiscard]] QString targetMin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMin"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] bool hasAddKeyword() const
    {
        return link.has(QStringLiteral("AddKeyword"));
    }

    [[nodiscard]] QString addKeyword(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddKeyword"), fallback);
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_FIGHT_LINK_SPEC_H
