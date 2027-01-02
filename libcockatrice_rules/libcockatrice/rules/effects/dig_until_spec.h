// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DIG_UNTIL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DIG_UNTIL_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DigUntil` link, shared by dig_until.cpp and dig_until_handler.cpp.
/// Drift preserved: checkDigUntil() enforces `== "True"` for boolean keys, while
/// dig_until_handler.cpp checks key presence for RememberFound$/RememberRevealed$ when marking
/// ctx.remembered->produced.
struct DigUntilSpec
{
    bool hasValidTgts = false;
    QString validTgtsRaw;

    bool hasDefined = false;
    QString definedRaw;   ///< untrimmed value for definedChoosers
    QString defined;      ///< trimmed `Defined$`, empty when absent
    QString definedOrYou; ///< trimmed `Defined$`, defaulting to "You" when absent

    bool hasValid = false;
    QString validOrCard; ///< trimmed `Valid$`, defaulting to "Card" when absent

    bool hasFoundDestination = false;
    QString foundDestination; ///< defaults to "Hand"

    bool hasFoundLibraryPosition = false;
    QString foundLibraryPosition;

    QString revealedDestination;     ///< defaults to "Library"
    QString revealedLibraryPosition; ///< defaults to "-1"

    bool hasRevealRandomOrder = false;
    QString revealRandomOrder;

    bool hasRememberFound = false;
    QString rememberFound;
    bool rememberFoundFlag = false;

    bool hasRememberRevealed = false;
    QString rememberRevealed;
    bool rememberRevealedFlag = false;

    bool hasAmount = false;
    QString amountRaw;
    std::optional<int> fixedAmount;
    std::optional<CountExpr> amountExpr;
    bool amountSupported = true;

    bool hasTapped = false;
    QString tapped;

    bool hasAttacking = false;
    QString attacking;

    bool hasShuffle = false;
    QString shuffle;

    bool hasGainControl = false;
    QString gainControl;

    bool hasImprintFound = false;
    QString imprintFound;
    bool imprintFoundFlag = false;

    bool hasImprintRevealed = false;
    QString imprintRevealed;
    bool imprintRevealedFlag = false;

    bool hasNoMoveRevealed = false;
    QString noMoveRevealed;
    bool noMoveRevealedFlag = false;

    bool hasForgetOtherRemembered = false;
    QString forgetOtherRemembered;

    bool hasOptionalFoundMove = false;
    QString optionalFoundMove;
    bool optionalFoundMoveFlag = false;

    bool hasOptionalNoDestination = false;
    QString optionalNoDestination;

    bool hasMinTotalCMC = false;
    bool minTotalCMCValid = true;

    bool hasMaxRevealed = false;
    bool maxRevealedValid = true;

    bool hasNoMoveFound = false;
    QString noMoveFound;
    bool noMoveFoundFlag = false;

    bool hasNoneFoundDestination = false;
    QString noneFoundDestination;

    bool hasNoneFoundLibraryPosition = false;
    QString noneFoundLibraryPosition; ///< defaults to "-1"

    bool hasShuffleCondition = false;
    QString shuffleCondition;

    static DigUntilSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const DigUntilSpec> cached(const ScriptAbility &ability,
                                                      const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DIG_UNTIL_SPEC_H
