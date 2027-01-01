// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_REPLACEMENT_BODY_LINK_SPEC_H
#define COCKATRICE_RULES_REPLACEMENT_BODY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the replacement body code reads from a link. Each has its absent-param default: an empty string, or false.
class ReplacementBodyLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choicePrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoicePrompt"), fallback);
    }

    [[nodiscard]] QString choiceTitle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChoiceTitle"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString clearRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearRemembered"), fallback);
    }

    [[nodiscard]] bool hasConditionCheckSVar() const
    {
        return link.has(QStringLiteral("ConditionCheckSVar"));
    }

    [[nodiscard]] QString conditionPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ConditionPresent"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] QString damageSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DamageSource"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDefinedPlayer() const
    {
        return link.has(QStringLiteral("DefinedPlayer"));
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString rememberChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChosen"), fallback);
    }

    [[nodiscard]] bool hasRememberDrawn() const
    {
        return link.has(QStringLiteral("RememberDrawn"));
    }

    [[nodiscard]] QString rememberRemoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRemoved"), fallback);
    }

    [[nodiscard]] QString sacValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SacValid"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_REPLACEMENT_BODY_LINK_SPEC_H
