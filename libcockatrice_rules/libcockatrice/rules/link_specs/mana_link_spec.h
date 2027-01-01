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

    [[nodiscard]] QString xColor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("XColor"), fallback);
    }

    [[nodiscard]] bool hasAddAbility() const
    {
        return link.has(QStringLiteral("AddAbility"));
    }

    [[nodiscard]] bool hasAddTriggersFrom() const
    {
        return link.has(QStringLiteral("AddTriggersFrom"));
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString announce(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Announce"), fallback);
    }

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString costDesc(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CostDesc"), fallback);
    }

    [[nodiscard]] bool hasEffectZone() const
    {
        return link.has(QStringLiteral("EffectZone"));
    }

    [[nodiscard]] QString effectZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EffectZone"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString invertValidSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("InvertValidSource"), fallback);
    }

    [[nodiscard]] QString manaRestriction(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ManaRestriction"), fallback);
    }

    [[nodiscard]] QString numDmg(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumDmg"), fallback);
    }

    [[nodiscard]] QString powerUp(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PowerUp"), fallback);
    }

    [[nodiscard]] bool hasReduceCost() const
    {
        return link.has(QStringLiteral("ReduceCost"));
    }

    [[nodiscard]] bool hasSetType() const
    {
        return link.has(QStringLiteral("SetType"));
    }

    [[nodiscard]] QString staticText(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Static"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }

    [[nodiscard]] bool hasValidPlayer() const
    {
        return link.has(QStringLiteral("ValidPlayer"));
    }

    [[nodiscard]] QString validSA(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSA"), fallback);
    }

    [[nodiscard]] QString validSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSource"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MANA_LINK_SPEC_H
