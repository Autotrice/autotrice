// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_VOTE_DONE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_VOTE_DONE_SPEC_H

#include "../card_script.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of an internal `DB$ VoteDone` link, shared by checkSupport() and vote_done_handler.cpp.
struct VoteDoneSpec
{
    struct VoteEntry
    {
        int voterId = 0;
        QString key;
    };

    QStringList revealEntries; ///< base64-decoded non-empty entries from VoteReveal$
    QList<VoteEntry> results;  ///< parsed `<playerId>=<key>` entries from VoteResults$
    bool resultsValid = true;

    static VoteDoneSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const VoteDoneSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_VOTE_DONE_SPEC_H
