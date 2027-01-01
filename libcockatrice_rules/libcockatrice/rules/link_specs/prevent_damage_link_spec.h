// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PREVENT_DAMAGE_LINK_SPEC_H
#define COCKATRICE_RULES_PREVENT_DAMAGE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the prevent damage code reads from a link. Each has its absent-param default: an empty string, or false.
class PreventDamageLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }

    [[nodiscard]] bool hasCardChoices() const
    {
        return link.has(QStringLiteral("CardChoices"));
    }

    [[nodiscard]] QString cardChoices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CardChoices"), fallback);
    }

    [[nodiscard]] QString combatDamage(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CombatDamage"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDividedAsYouChoose() const
    {
        return link.has(QStringLiteral("DividedAsYouChoose"));
    }

    [[nodiscard]] bool hasPlayerChoices() const
    {
        return link.has(QStringLiteral("PlayerChoices"));
    }

    [[nodiscard]] bool hasPreventionSubAbility() const
    {
        return link.has(QStringLiteral("PreventionSubAbility"));
    }

    [[nodiscard]] QString random(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Random"), fallback);
    }

    [[nodiscard]] bool hasShieldEffectTarget() const
    {
        return link.has(QStringLiteral("ShieldEffectTarget"));
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PREVENT_DAMAGE_LINK_SPEC_H
