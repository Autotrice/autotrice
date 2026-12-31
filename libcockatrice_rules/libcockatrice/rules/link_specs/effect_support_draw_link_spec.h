// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECT_SUPPORT_DRAW_LINK_SPEC_H
#define COCKATRICE_RULES_EFFECT_SUPPORT_DRAW_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the effect support draw code reads from a script line. Each has its absent-param default: an empty string,
/// or false.
class EffectSupportDrawLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasActivePhases() const
    {
        return link.has(QStringLiteral("ActivePhases"));
    }

    [[nodiscard]] QString activePhases(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActivePhases"), fallback);
    }

    [[nodiscard]] bool hasActiveZones() const
    {
        return link.has(QStringLiteral("ActiveZones"));
    }

    [[nodiscard]] QString activeZones(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ActiveZones"), fallback);
    }

    [[nodiscard]] QString hellbent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Hellbent"), fallback);
    }

    [[nodiscard]] QString isPresent(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("IsPresent"), fallback);
    }

    [[nodiscard]] QString number(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Number"), fallback);
    }

    [[nodiscard]] QString playerTurn(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PlayerTurn"), fallback);
    }

    [[nodiscard]] QString presentCompare(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PresentCompare"), fallback);
    }

    [[nodiscard]] QString presentZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PresentZone"), fallback);
    }

    [[nodiscard]] bool hasValidCause() const
    {
        return link.has(QStringLiteral("ValidCause"));
    }

    [[nodiscard]] QString validCause(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCause"), fallback);
    }

    [[nodiscard]] QString validPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidPlayer"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECT_SUPPORT_DRAW_LINK_SPEC_H
