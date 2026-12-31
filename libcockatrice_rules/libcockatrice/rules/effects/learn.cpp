// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Learn: the support side. The resolve side is game/effects/learn_handler.cpp in the network library.
//
// "You may reveal a Lesson card you own from outside the game and put it into your hand, or discard a card to draw
// a card." The server offers a Lesson in the caster's sideboard and the rummage (discard a card, then draw one), or
// nothing. A plain `DB$ Learn` is read; conditions and other parameters stay manual.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkLearn(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {};
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerLearnChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkLearn);
    check.changesBoard = false;
    check.changesHand = true;
    check.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("Learn"), check);
}

} // namespace rules
