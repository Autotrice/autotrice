// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// VoteDone: the support side. The resolve side is game/effects/vote_done_handler.cpp in the network library.
//
// The markers a finished vote plans (voteexpand): `VoteDone | VoteReveal$ ...` before its branches tells the table
// the votes, and `VoteDone | VoteResults$ ...` after them notes who voted for what, for the cards that watch it
// (Mode$ Vote). Nothing in a card script names it.

#include "../check_context.h"
#include "../effect_registry.h"
#include "effect_spec_cache.h"
#include "vote_done_spec.h"

#include <QByteArray>

namespace rules
{

VoteDoneSpec VoteDoneSpec::parse(const ScriptAbility &ability)
{
    VoteDoneSpec spec;
    const QString reveal = ability.param(QStringLiteral("VoteReveal"));
    if (!reveal.isEmpty()) {
        for (const QString &part : reveal.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString entry = QString::fromUtf8(QByteArray::fromBase64(part.toLatin1()));
            if (!entry.isEmpty()) {
                spec.revealEntries.append(entry);
            }
        }
    }
    for (const QString &part :
         ability.param(QStringLiteral("VoteResults")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList fields = part.split(QLatin1Char('='));
        bool ok = false;
        const int voterId = fields.value(0).toInt(&ok);
        if (fields.size() != 2 || !ok) {
            spec.results.clear();
            spec.resultsValid = false;
            break;
        }
        spec.results.append({voterId, fields.at(1)});
    }
    return spec;
}

std::shared_ptr<const VoteDoneSpec> VoteDoneSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<VoteDoneSpec>(link, &VoteDoneSpec::parse);
}

namespace
{

QStringList checkVoteDone(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"VoteResults", "VoteReveal"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    (void)VoteDoneSpec::cached(ability);
    return reasons;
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
