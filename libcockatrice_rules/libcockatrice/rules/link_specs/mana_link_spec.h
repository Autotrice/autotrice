// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MANA_LINK_SPEC_H
#define COCKATRICE_RULES_MANA_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the mana code reads from a link. Each has its absent-param default: an empty string, or false.
class ManaLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAddsKeywords() const
    {
        return link.has(QStringLiteral("AddsKeywords"));
    }

    [[nodiscard]] QString addsKeywords(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddsKeywords"), fallback);
    }

    [[nodiscard]] QString addsKeywordsUntil(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddsKeywordsUntil"), fallback);
    }

    [[nodiscard]] QString addsKeywordsValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AddsKeywordsValid"), fallback);
    }

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString drainMana(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DrainMana"), fallback);
    }

    [[nodiscard]] QString manaAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ManaAbility"), fallback);
    }

    [[nodiscard]] QString produced(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Produced"), fallback);
    }

    [[nodiscard]] bool hasRestrictValid() const
    {
        return link.has(QStringLiteral("RestrictValid"));
    }

    [[nodiscard]] QString restrictValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RestrictValid"), fallback);
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MANA_LINK_SPEC_H
