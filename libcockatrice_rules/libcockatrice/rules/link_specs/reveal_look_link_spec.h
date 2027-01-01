// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REVEAL_LOOK_LINK_SPEC_H
#define COCKATRICE_RULES_REVEAL_LOOK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the reveal look code reads from a link. Each has its absent-param default: an empty string, or false.
class RevealLookLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString payerIsYou(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PayerIsYou"), fallback);
    }

    [[nodiscard]] bool hasRearrangePlayer() const
    {
        return link.has(QStringLiteral("RearrangePlayer"));
    }

    [[nodiscard]] QString rearrangePlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RearrangePlayer"), fallback);
    }

    [[nodiscard]] bool hasRevealAllValid() const
    {
        return link.has(QStringLiteral("RevealAllValid"));
    }

    [[nodiscard]] QString revealAllValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealAllValid"), fallback);
    }

    [[nodiscard]] bool hasRevealDefined() const
    {
        return link.has(QStringLiteral("RevealDefined"));
    }

    [[nodiscard]] QString revealDefined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealDefined"), fallback);
    }

    [[nodiscard]] bool hasRevealValid() const
    {
        return link.has(QStringLiteral("RevealValid"));
    }

    [[nodiscard]] QString revealValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealValid"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString zone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Zone"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_REVEAL_LOOK_LINK_SPEC_H
