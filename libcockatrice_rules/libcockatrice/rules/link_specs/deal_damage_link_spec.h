// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DEAL_DAMAGE_LINK_SPEC_H
#define COCKATRICE_RULES_DEAL_DAMAGE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the deal damage code reads from a link. Each has its absent-param default: an empty string, or false.
class DealDamageLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString damageSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DamageSource"), fallback);
    }

    [[nodiscard]] bool hasDivideEvenly() const
    {
        return link.has(QStringLiteral("DivideEvenly"));
    }

    [[nodiscard]] bool hasDividedAsYouChoose() const
    {
        return link.has(QStringLiteral("DividedAsYouChoose"));
    }

    [[nodiscard]] bool hasDividerOnResolution() const
    {
        return link.has(QStringLiteral("DividerOnResolution"));
    }

    [[nodiscard]] QString excessDamage(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessDamage"), fallback);
    }

    [[nodiscard]] QString excessDamageCondition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessDamageCondition"), fallback);
    }

    [[nodiscard]] QString excessSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVar"), fallback);
    }

    [[nodiscard]] QString excessSVarCondition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVarCondition"), fallback);
    }

    [[nodiscard]] QString noPrevention(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoPrevention"), fallback);
    }

    [[nodiscard]] QString numDmg(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumDmg"), fallback);
    }

    [[nodiscard]] QString relativeTarget(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RelativeTarget"), fallback);
    }

    [[nodiscard]] QString rememberAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAmount"), fallback);
    }

    [[nodiscard]] QString rememberDamaged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDamaged"), fallback);
    }

    [[nodiscard]] QString rememberRedirectedExcess(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRedirectedExcess"), fallback);
    }

    [[nodiscard]] QString replaceDyingCondition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplaceDyingCondition"), fallback);
    }

    [[nodiscard]] QString replaceDyingDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplaceDyingDefined"), fallback);
    }

    [[nodiscard]] bool hasValidCards() const
    {
        return link.has(QStringLiteral("ValidCards"));
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidPlayers() const
    {
        return link.has(QStringLiteral("ValidPlayers"));
    }

    [[nodiscard]] QString validPlayers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayers"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DEAL_DAMAGE_LINK_SPEC_H
