// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ADD_PHASE_H
#define COCKATRICE_RULES_EFFECTS_ADD_PHASE_H

#include <QList>
#include <QString>

namespace rules
{
namespace addphase
{

/// `ConditionPhases$` is a comma list of phase names; `Main` stands for both main phases. Returns false when any
/// name is unknown. Fills @p out when given.
bool parseConditionPhases(const QString &list, QList<int> *out);

/// The phase number Forge's `ExtraPhase$`/`AfterPhase$`/`FollowedBy$` name (`Upkeep` 1, `Draw` 2, `Main1`/`Main` 3,
/// `BeginCombat`/`Combat` 4, `DeclareAttackers` 5, `DeclareBlockers` 6, `CombatDamage` 7, `EndCombat` 8, `Main2` 9,
/// `End`/`Cleanup` 10), or false (leaving *out untouched) when @p name isn't one of them.
bool phaseNumber(const QString &name, int *out);
/// Whether @p name is one of the phase names phaseNumber() reads.
bool phaseNumber(const QString &name);

/// `ExtraPhase$ Combat` inserts a whole extra combat (begin combat through end of combat, EXTRA-PHASES), not only
/// its first step; every other name is a single phase, so its own exit is @p startPhase itself.
int extraPhaseExit(const QString &name, int startPhase);

} // namespace addphase
} // namespace rules

#endif
