// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DISCARD_SACRIFICE_LINK_SPEC_H
#define COCKATRICE_RULES_DISCARD_SACRIFICE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the discard sacrifice code reads from a link. Each has its absent-param default: an empty string, or false.
class DiscardSacrificeLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAmount() const
    {
        return link.has(QStringLiteral("Amount"));
    }

    [[nodiscard]] QString anyNumber(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AnyNumber"), fallback);
    }

    [[nodiscard]] bool hasChangeNum() const
    {
        return link.has(QStringLiteral("ChangeNum"));
    }

    [[nodiscard]] QString definedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedCards"), fallback);
    }

    [[nodiscard]] QString destroy(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destroy"), fallback);
    }

    [[nodiscard]] QString exploit(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Exploit"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString payerIsYou(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PayerIsYou"), fallback);
    }

    [[nodiscard]] QString random(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Random"), fallback);
    }

    [[nodiscard]] QString rememberDiscarded(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscarded"), fallback);
    }

    [[nodiscard]] QString rememberDiscardingPlayers(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDiscardingPlayers"), fallback);
    }

    [[nodiscard]] QString rememberSacrificed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberSacrificed"), fallback);
    }

    [[nodiscard]] bool hasRevealNumber() const
    {
        return link.has(QStringLiteral("RevealNumber"));
    }

    [[nodiscard]] QString sacEachValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SacEachValid"), fallback);
    }

    [[nodiscard]] QString strictAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StrictAmount"), fallback);
    }

    [[nodiscard]] QString unlessType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UnlessType"), fallback);
    }

    [[nodiscard]] bool hasValidCard() const
    {
        return link.has(QStringLiteral("ValidCard"));
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DISCARD_SACRIFICE_LINK_SPEC_H
