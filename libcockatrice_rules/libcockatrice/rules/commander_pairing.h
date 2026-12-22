// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_COMMANDER_PAIRING_H
#define COCKATRICE_RULES_COMMANDER_PAIRING_H

#include "card_script.h"

#include <QString>

/**
 * Whether two cards may be a commander pair (CR 702.124): Partner, Partner with <name>, Partner variants
 * such as Friends forever, Choose a Background + a Background enchantment, Doctor's companion + a Time
 * Lord Doctor creature. Advisory only: callers show the reason as a notice and never block the choice.
 * Inputs are Forge script faces (`Name:`, `Types:`, `K:` lines); nothing here knows about game state.
 */
namespace rules
{

struct CommanderPairResult
{
    bool ok = false;
    /// Empty when ok. Otherwise a short sentence naming why the two cards do not pair.
    QString reason;
    /// When ok: the rule that allowed it ("Partner", "Partner with", "Friends forever", "Background",
    /// "Doctor's companion"); the partner variant text for `Partner:<variant>`.
    QString rule;
};

/// Decides the pair from the two faces' name, `Types:` and `K:` lines. Order of the arguments does not matter.
CommanderPairResult checkCommanderPair(const CardFace &a, const CardFace &b);

} // namespace rules

#endif // COCKATRICE_RULES_COMMANDER_PAIRING_H
