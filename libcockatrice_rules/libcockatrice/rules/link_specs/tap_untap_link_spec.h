// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TAP_UNTAP_LINK_SPEC_H
#define COCKATRICE_RULES_TAP_UNTAP_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the tap untap code reads from a link. Each has its absent-param default: an empty string, or false.
class TapUntapLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasCardChoices() const
    {
        return link.has(QStringLiteral("CardChoices"));
    }

    [[nodiscard]] QString cardChoices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CardChoices"), fallback);
    }

    [[nodiscard]] bool hasChoiceAmount() const
    {
        return link.has(QStringLiteral("ChoiceAmount"));
    }

    [[nodiscard]] QString choiceAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceAmount"), fallback);
    }

    [[nodiscard]] QString choiceExactly(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceExactly"), fallback);
    }

    [[nodiscard]] bool hasChoicePrompt() const
    {
        return link.has(QStringLiteral("ChoicePrompt"));
    }

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] QString crewPower(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CrewPower"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasRememberTapped() const
    {
        return link.has(QStringLiteral("RememberTapped"));
    }

    [[nodiscard]] QString rememberTapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTapped"), fallback);
    }

    [[nodiscard]] QString tapper(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapper"), fallback);
    }

    [[nodiscard]] QString untapExactly(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UntapExactly"), fallback);
    }

    [[nodiscard]] bool hasUntapType() const
    {
        return link.has(QStringLiteral("UntapType"));
    }

    [[nodiscard]] QString untapType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UntapType"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TAP_UNTAP_LINK_SPEC_H
