// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Fog: the support side. The resolve side is game/effects/fog_handler.cpp in the network library.
//
// "Prevent all combat damage that would be dealt this turn." Takes no other parameter.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkFog(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed;
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerFogChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkFog);
    check.changesBoard = true;
    registry.add(QStringLiteral("Fog"), check);
}

} // namespace rules
