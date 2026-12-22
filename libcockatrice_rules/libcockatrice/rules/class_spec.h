// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CLASS_SPEC_H
#define COCKATRICE_RULES_CLASS_SPEC_H

#include "card_script.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * KW-CLASS (CR 716): a Class enchantment's `K:Class:<level>:<cost>:AddTrigger$ X | AddStaticAbility$ Y` lines. The card
 * enters at level 1; paying a level's cost as a sorcery-speed activated ability gains the next level, and that
 * level's abilities then apply.
 *
 * The level is kept as LEVEL counters on the card, one per level gained (level N has N-1 of them), so it is cleared on
 * a zone change, sent on reconnect and put back by undo with the card's other counters. synthesize() writes each
 * level as the generic Forge shapes the server already runs:
 *  - the level-up ability `AB$ PutCounter | Cost$ <cost> | Defined$ Self | CounterType$ LEVEL | SorcerySpeed$ True`,
 *    gated by `IsPresent$ Card.Self+counters_EQ<N-2>_LEVEL` so a level can't be skipped or repeated;
 *  - each trigger and static the level adds, with `IsPresent$ Card.Self+counters_GE<N-1>_LEVEL` appended.
 *
 * Anything else about a Class (a `ClassLevelGained` trigger, an added replacement effect, levels that do not run
 * 2, 3, ... in order, a gate already on the added line) leaves the whole Class manual: nothing is synthesized and the
 * reasons are reported against the keyword.
 */
struct ClassSpec
{
    /// The counter that stands for a level gained.
    static QString levelCounter();

    /// Why the face's `K:Class` lines can't be automated (`keyword:Class.level-trigger`, ...); empty when they can,
    /// or when the face has no Class keyword.
    static QStringList problems(const CardFace &face);

    /// True when the face has at least one `K:Class` line.
    static bool present(const CardFace &face);

    /// Appends the level-up abilities and the gated triggers and statics to @p face. Does nothing when problems()
    /// is not empty or the face has no Class keyword.
    static void synthesize(CardFace &face);
};

} // namespace rules

#endif
