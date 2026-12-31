// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Cascade (CR 702.85): the support side. The resolve side is game/effects/cascade_handler.cpp in the network library.
// `K:Cascade` is expanded by CardScript::parse into a SpellCast trigger on the spell itself whose Execute is `DB$
// Cascade`. The link takes no parameters: the caster exiles from the top of their own library until a nonland card with
// a lesser mana value than the cascading spell, may cast it for free, and puts the rest on the bottom in a random
// order.

#include "../check_context.h"
#include "../effect_registry.h"

#include <QSet>

namespace rules
{

namespace
{

QStringList checkCascade(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed;
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerCascadeChecks(EffectRegistry &registry)
{
    EffectCheck cascade;
    cascade.check = listCheck(checkCascade);
    cascade.changesHand = false;
    cascade.changesBoard = true;
    registry.add(QStringLiteral("Cascade"), cascade);
}

} // namespace rules
