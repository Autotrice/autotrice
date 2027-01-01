// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CARD_EFFECTS_LINK_SPEC_H
#define COCKATRICE_RULES_CARD_EFFECTS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the card effects code reads from a link. Each has its absent-param default: an empty string, or false.
class CardEffectsLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString canRepeatModes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CanRepeatModes"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] bool hasClearNotedCardsFor() const
    {
        return link.has(QStringLiteral("ClearNotedCardsFor"));
    }

    [[nodiscard]] QString clearNotedCardsFor(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClearNotedCardsFor"), fallback);
    }

    [[nodiscard]] bool hasExcessSVar() const
    {
        return link.has(QStringLiteral("ExcessSVar"));
    }

    [[nodiscard]] QString excessSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExcessSVar"), fallback);
    }

    [[nodiscard]] QString rememberChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChanged"), fallback);
    }

    [[nodiscard]] QString rememberLKI(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberLKI"), fallback);
    }

    [[nodiscard]] QString rememberTargets(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberTargets"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] bool hasTargetingPlayer() const
    {
        return link.has(QStringLiteral("TargetingPlayer"));
    }

    [[nodiscard]] QString targetingPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetingPlayer"), fallback);
    }

    [[nodiscard]] QString targetingPlayerControls(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetingPlayerControls"), fallback);
    }

    [[nodiscard]] QString targetsAtRandom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetsAtRandom"), fallback);
    }

    [[nodiscard]] QString tgtPrompt(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtPrompt"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] QString __RepeatLinks(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("__RepeatLinks"), fallback);
    }

    [[nodiscard]] bool has__RepeatPass() const
    {
        return link.has(QStringLiteral("__RepeatPass"));
    }

    [[nodiscard]] QString cantFizzle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CantFizzle"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString radiance(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Radiance"), fallback);
    }

    [[nodiscard]] QString rememberDamaged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberDamaged"), fallback);
    }

    [[nodiscard]] QString unlessCost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UnlessCost"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_CARD_EFFECTS_LINK_SPEC_H
