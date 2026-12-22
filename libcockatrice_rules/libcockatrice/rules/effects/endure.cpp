// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Endure (CR 701.63): the support side. The resolve side is game/effects/endure_handler.cpp in the network library.
//
// "This creature endures N": put N +1/+1 counters on it or create an N/N white Spirit creature token, the controller's
// choice. The creature is the ability's own permanent or Defined$; N is an integer or an SVar count (Num$).

#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkEndure(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Num", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Endure"));
    }
    return reasons;
}

} // namespace

void registerEndureChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkEndure;
    check.changesBoard = true;
    registry.add(QStringLiteral("Endure"), check);
}

} // namespace rules
