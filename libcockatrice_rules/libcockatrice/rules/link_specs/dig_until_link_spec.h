// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DIG_UNTIL_LINK_SPEC_H
#define COCKATRICE_RULES_DIG_UNTIL_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the dig until code reads from a link. Each has its absent-param default: an empty string, or false.
class DigUntilLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] bool hasAttacking() const
    {
        return link.has(QStringLiteral("Attacking"));
    }

    [[nodiscard]] QString attacking(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Attacking"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString forgetOtherRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherRemembered"), fallback);
    }

    [[nodiscard]] bool hasFoundDestination() const
    {
        return link.has(QStringLiteral("FoundDestination"));
    }

    [[nodiscard]] QString foundDestination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FoundDestination"), fallback);
    }

    [[nodiscard]] bool hasGainControl() const
    {
        return link.has(QStringLiteral("GainControl"));
    }

    [[nodiscard]] QString gainControl(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("GainControl"), fallback);
    }

    [[nodiscard]] bool hasMaxRevealed() const
    {
        return link.has(QStringLiteral("MaxRevealed"));
    }

    [[nodiscard]] bool hasMinTotalCMC() const
    {
        return link.has(QStringLiteral("MinTotalCMC"));
    }

    [[nodiscard]] bool hasNoneFoundDestination() const
    {
        return link.has(QStringLiteral("NoneFoundDestination"));
    }

    [[nodiscard]] QString noneFoundDestination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoneFoundDestination"), fallback);
    }

    [[nodiscard]] QString noneFoundLibraryPosition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoneFoundLibraryPosition"), fallback);
    }

    [[nodiscard]] bool hasOptionalNoDestination() const
    {
        return link.has(QStringLiteral("OptionalNoDestination"));
    }

    [[nodiscard]] QString optionalNoDestination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OptionalNoDestination"), fallback);
    }

    [[nodiscard]] bool hasRememberFound() const
    {
        return link.has(QStringLiteral("RememberFound"));
    }

    [[nodiscard]] bool hasRememberRevealed() const
    {
        return link.has(QStringLiteral("RememberRevealed"));
    }

    [[nodiscard]] QString revealRandomOrder(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealRandomOrder"), fallback);
    }

    [[nodiscard]] QString revealedDestination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealedDestination"), fallback);
    }

    [[nodiscard]] QString revealedLibraryPosition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealedLibraryPosition"), fallback);
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] QString shuffleCondition(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ShuffleCondition"), fallback);
    }

    [[nodiscard]] QString tapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapped"), fallback);
    }

    [[nodiscard]] QString valid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Valid"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DIG_UNTIL_LINK_SPEC_H
