// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AttackExert: the support side. The resolve side is game/effects/attack_exert_handler.cpp in the network library.
// A synthetic link the server builds for an OptionalAttackCost offer (see optional_attack_cost.h): exert Self.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkAttackExert(const ScriptAbility &ability, bool playerChosen)
{
    // The link names no parameters: it always exerts the offering creature itself.
    static const QSet<QString> allowed;
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerAttackExertChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkAttackExert);
    registry.add(QStringLiteral("AttackExert"), check);
}

} // namespace rules
