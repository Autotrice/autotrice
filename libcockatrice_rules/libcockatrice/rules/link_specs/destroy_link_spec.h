// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DESTROY_LINK_SPEC_H
#define COCKATRICE_RULES_DESTROY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the destroy code reads from a link. Each has its absent-param default: an empty string, or false.
class DestroyLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString forgetOtherTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherTargets"), fallback);
    }

    [[nodiscard]] bool hasMaxTotalTargetCMC() const
    {
        return link.has(QStringLiteral("MaxTotalTargetCMC"));
    }

    [[nodiscard]] QString maxTotalTargetCMC(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MaxTotalTargetCMC"), fallback);
    }

    [[nodiscard]] QString noRegenValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoRegenValid"), fallback);
    }

    [[nodiscard]] QString rememberAllObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberAllObjects"), fallback);
    }

    [[nodiscard]] QString rememberDestroyed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDestroyed"), fallback);
    }

    [[nodiscard]] QString rememberLKI(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberLKI"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DESTROY_LINK_SPEC_H
