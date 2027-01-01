// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LIFE_LINK_SPEC_H
#define COCKATRICE_RULES_LIFE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the life code reads from a link. Each has its absent-param default: an empty string, or false.
class LifeLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString forgetOtherTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherTargets"), fallback);
    }

    [[nodiscard]] QString lifeAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LifeAmount"), fallback);
    }

    [[nodiscard]] QString mode(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mode"), fallback);
    }

    [[nodiscard]] bool hasRedistribute() const
    {
        return link.has(QStringLiteral("Redistribute"));
    }

    [[nodiscard]] QString rememberDifference(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDifference"), fallback);
    }

    [[nodiscard]] QString rememberOwnLoss(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberOwnLoss"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }

    [[nodiscard]] QString targetMax(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetMax"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LIFE_LINK_SPEC_H
