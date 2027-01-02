// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_REMOVE_FROM_COMBAT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_REMOVE_FROM_COMBAT_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of `RemoveFromCombat` and `ChangeCombatants` links, shared by
/// remove_from_combat.cpp and remove_from_combat_handler.cpp.
struct RemoveFromCombatSpec
{
    bool hasValidTgts = false;
    TargetSpec validTgts;
    QString targetMin;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    bool hasUnblockCreaturesBlockedOnlyBy = false;
    QString unblockCreaturesBlockedOnlyBy;

    bool hasRememberRemovedFromCombat = false;
    QString rememberRemovedFromCombat;

    QString attacking;
    QString optional;

    static RemoveFromCombatSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const RemoveFromCombatSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_REMOVE_FROM_COMBAT_SPEC_H
