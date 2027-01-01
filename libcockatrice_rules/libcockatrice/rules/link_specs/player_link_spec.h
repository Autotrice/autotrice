// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PLAYER_LINK_SPEC_H
#define COCKATRICE_RULES_PLAYER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the player code reads from a link. Each has its absent-param default: an empty string, or false.
class PlayerLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString combatMana(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CombatMana"), fallback);
    }

    [[nodiscard]] QString persistentMana(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PersistentMana"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString firstForetell(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FirstForetell"), fallback);
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }

    [[nodiscard]] QString validSpell(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSpell"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PLAYER_LINK_SPEC_H
