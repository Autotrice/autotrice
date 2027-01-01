// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_GAME_LINK_SPEC_H
#define COCKATRICE_RULES_GAME_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the game code reads from a script line. Each has its absent-param default: an empty string, or false.
class GameLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString activeZones(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActiveZones"), fallback);
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString changeNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeNum"), fallback);
    }

    [[nodiscard]] QString controlOpponentsSearchingLibrary(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ControlOpponentsSearchingLibrary"), fallback);
    }

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString counterNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterNum"), fallback);
    }

    [[nodiscard]] QString counterType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CounterType"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] bool hasLayer() const
    {
        return link.has(QStringLiteral("Layer"));
    }

    [[nodiscard]] QString layer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Layer"), fallback);
    }

    [[nodiscard]] QString mandatory(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mandatory"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] bool hasReplaceWith() const
    {
        return link.has(QStringLiteral("ReplaceWith"));
    }

    [[nodiscard]] bool hasSubAbility() const
    {
        return link.has(QStringLiteral("SubAbility"));
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] QString validLoseReason(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidLoseReason"), fallback);
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_GAME_LINK_SPEC_H
