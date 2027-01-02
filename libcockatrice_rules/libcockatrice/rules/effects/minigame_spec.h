// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MINIGAME_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MINIGAME_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `Clash` / `TwoPiles` link keys read by `minigame_expand.h`.
struct MinigameSpec
{
    QString chooserRaw;
    bool hasChosenPile = false;
    QString clashLogRaw;
    QString clashMovesRaw;
    QString clashResultsRaw;
    QString definedRaw;
    QString defined;
    QString definedCards;
    bool hasDefinedPiles = false;
    QString definedPiles;
    QString faceDown;
    bool keepRemembered = false;
    bool hasLibraryPosition = false;
    QString originRaw;
    QString pileStepRaw;
    bool rememberChosen = false;
    bool rememberClasher = false;
    QString separatorRaw;
    bool hasUnchosenPile = false;
    bool hasValidCards = false;
    QString validCardsRaw;
    QString validCards;
    bool hasValidTgts = false;
    QString winSubAbility;
    QString zone;
    bool hasNumCards = false;
    bool numCardsOk = false;
    int numCards = 0;
    bool hasOptional = false;
    bool hasUnless = false;
    bool hasUnlessCost = false;

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static MinigameSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        MinigameSpec spec;
        spec.chooserRaw = ability.param(QStringLiteral("Chooser"));
        spec.hasChosenPile = ability.has(QStringLiteral("ChosenPile"));
        spec.clashLogRaw = ability.param(QStringLiteral("ClashLog"));
        spec.clashMovesRaw = ability.param(QStringLiteral("ClashMoves"));
        spec.clashResultsRaw = ability.param(QStringLiteral("ClashResults"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.definedCards = ability.param(QStringLiteral("DefinedCards")).trimmed();
        spec.hasDefinedPiles = ability.has(QStringLiteral("DefinedPiles"));
        spec.definedPiles = ability.param(QStringLiteral("DefinedPiles")).trimmed();
        spec.faceDown = ability.param(QStringLiteral("FaceDown")).trimmed();
        spec.keepRemembered = saysTrue(ability.param(QStringLiteral("KeepRemembered")));
        spec.hasLibraryPosition = ability.has(QStringLiteral("LibraryPosition"));
        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.pileStepRaw = ability.param(QStringLiteral("PileStep"));
        spec.rememberChosen = saysTrue(ability.param(QStringLiteral("RememberChosen")));
        spec.rememberClasher = saysTrue(ability.param(QStringLiteral("RememberClasher")));
        spec.separatorRaw = ability.param(QStringLiteral("Separator"));
        spec.hasUnchosenPile = ability.has(QStringLiteral("UnchosenPile"));
        spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        spec.validCards = spec.validCardsRaw.trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.winSubAbility = ability.param(QStringLiteral("WinSubAbility")).trimmed();
        spec.zone = ability.param(QStringLiteral("Zone")).trimmed();
        spec.hasNumCards = ability.has(QStringLiteral("NumCards"));
        spec.numCards = ability.param(QStringLiteral("NumCards")).trimmed().toInt(&spec.numCardsOk);
        spec.hasOptional = ability.has(QStringLiteral("Optional"));
        spec.hasUnless = ability.has(QStringLiteral("Unless"));
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        return spec;
    }

    static std::shared_ptr<const MinigameSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<MinigameSpec>(ability, &MinigameSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MINIGAME_SPEC_H
