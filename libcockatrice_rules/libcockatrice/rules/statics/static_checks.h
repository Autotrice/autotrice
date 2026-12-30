// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_STATICS_STATIC_CHECKS_H
#define COCKATRICE_RULES_STATICS_STATIC_CHECKS_H

#include "../card_script.h"

#include <QStringList>

namespace rules
{
namespace statics
{

// Internal to libcockatrice_rules: one function per static mode, called in order by checkStatic
// (script_support.cpp). Each returns true when it recognised the static (its reasons, if any, are
// appended and the remaining checks are skipped) and false when the static is not its mode.

bool checkCombatRestriction(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkLandPlays(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkHandSize(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkUntapOther(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
/// Mode$ RollDiceIncrement (Xenosquirrels, Night Shift of the Living Dead).
bool checkRollAdjust(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkPanharmonicon(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkCostModifier(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkManaConvert(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkMayPlay(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkMayLookAt(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkCastRestriction(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkCantAttach(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkCantTarget(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
bool checkAlternativeCost(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);
/// Mode$ ManaRestriction (a spell's own spend rule), Mode$ SetCost (RaiseTo) and Mode$ Devotion.
bool checkSpendRules(const CardFace &face, const ScriptAbility &ability, QStringList &reasons);

/// Mode$ Continuous (the fall-through): appends every reason the static stays manual. @p manualReasons, when given,
/// receives the support-only reasons for granted keywords whose trigger, permission or cost is left to the players.
void checkContinuous(const CardFace &face,
                     const ScriptAbility &ability,
                     QStringList &reasons,
                     QStringList *manualReasons = nullptr);

} // namespace statics
} // namespace rules

#endif
