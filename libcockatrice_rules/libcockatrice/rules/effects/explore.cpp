// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Explore (CR 701.44): the support side. The resolve side is game/effects/explore_handler.cpp in the network library.
//
// The creature explores once (Num$ other than 1 stays manual), named by Defined$ (Self when absent). A creature chosen
// by a target (ValidTgts$, one target) explores too.

#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkExplore(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Defined", "Num", "ValidTgts"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // W23: a single targeted creature ("target creature you control explores"); players can't explore.
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (ability.has(QStringLiteral("Num")) && ability.param(QStringLiteral("Num")).trimmed() != QLatin1String("1")) {
        reasons.append(QStringLiteral("param:Explore.Num"));
    }
    return reasons;
}

} // namespace

void registerExploreChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkExplore;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Explore"), check);
}

} // namespace rules
