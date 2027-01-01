// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_MINIGAME_LINK_SPEC_H
#define COCKATRICE_RULES_MINIGAME_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the minigame code reads from a link. Each has its absent-param default: an empty string, or false.
class MinigameLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString chooser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Chooser"), fallback);
    }

    [[nodiscard]] bool hasChosenPile() const
    {
        return link.has(QStringLiteral("ChosenPile"));
    }

    [[nodiscard]] QString clashLog(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClashLog"), fallback);
    }

    [[nodiscard]] QString clashMoves(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClashMoves"), fallback);
    }

    [[nodiscard]] QString clashResults(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ClashResults"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString definedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedCards"), fallback);
    }

    [[nodiscard]] bool hasDefinedPiles() const
    {
        return link.has(QStringLiteral("DefinedPiles"));
    }

    [[nodiscard]] QString definedPiles(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedPiles"), fallback);
    }

    [[nodiscard]] QString faceDown(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FaceDown"), fallback);
    }

    [[nodiscard]] QString keepRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("KeepRemembered"), fallback);
    }

    [[nodiscard]] bool hasLibraryPosition() const
    {
        return link.has(QStringLiteral("LibraryPosition"));
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString pileStep(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PileStep"), fallback);
    }

    [[nodiscard]] QString rememberChosen(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChosen"), fallback);
    }

    [[nodiscard]] QString rememberClasher(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberClasher"), fallback);
    }

    [[nodiscard]] QString separator(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Separator"), fallback);
    }

    [[nodiscard]] bool hasUnchosenPile() const
    {
        return link.has(QStringLiteral("UnchosenPile"));
    }

    [[nodiscard]] bool hasValidCards() const
    {
        return link.has(QStringLiteral("ValidCards"));
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString winSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WinSubAbility"), fallback);
    }

    [[nodiscard]] QString zone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Zone"), fallback);
    }

    [[nodiscard]] bool hasNumCards() const
    {
        return link.has(QStringLiteral("NumCards"));
    }

    [[nodiscard]] QString numCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NumCards"), fallback);
    }

    [[nodiscard]] bool hasOptional() const
    {
        return link.has(QStringLiteral("Optional"));
    }

    [[nodiscard]] bool hasUnless() const
    {
        return link.has(QStringLiteral("Unless"));
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_MINIGAME_LINK_SPEC_H
