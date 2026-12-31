// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// VoteDone: the support side. The resolve side is game/effects/vote_done_handler.cpp in the network library.
//
// The markers a finished vote plans (voteexpand): `VoteDone | VoteReveal$ ...` before its branches tells the table
// the votes, and `VoteDone | VoteResults$ ...` after them notes who voted for what, for the cards that watch it
// (Mode$ Vote). Nothing in a card script names it.

#include "../check_context.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkVoteDone(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"VoteResults", "VoteReveal"};
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerVoteDoneChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkVoteDone);
    check.changesBoard = false;
    registry.add(QStringLiteral("VoteDone"), check);
}

} // namespace rules
