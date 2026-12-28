// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// VoteDone: the support side. The resolve side is game/effects/vote_done_handler.cpp in the network library.
//
// The marker a finished vote plans after its branches (voteexpand): it notes who voted for what, for the cards that
// watch it (Mode$ Vote). Nothing in a card script names it.

#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkVoteDone(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"VoteResults"};
    return checkLinkParams(ability, allowed, playerChosen);
}

} // namespace

void registerVoteDoneChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkVoteDone;
    check.changesBoard = false;
    registry.add(QStringLiteral("VoteDone"), check);
}

} // namespace rules
