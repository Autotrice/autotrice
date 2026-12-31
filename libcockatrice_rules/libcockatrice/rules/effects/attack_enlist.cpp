// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AttackEnlist: the support side. The resolve side is game/effects/attack_enlist_handler.cpp in the network library.
// A synthetic link the server builds for an OptionalAttackCost offer (see optional_attack_cost.h): tap a nonattacking
// creature you control without summoning sickness and add its power to the offering attacker until end of turn.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkAttackEnlist(const ScriptAbility &ability, bool playerChosen)
{
    // The link names no parameters: the creature to tap is picked as the offer resolves.
    static const QSet<QString> allowed;
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerAttackEnlistChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkAttackEnlist);
    registry.add(QStringLiteral("AttackEnlist"), check);
}

} // namespace rules
