// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_VOTE_STATIC_H
#define COCKATRICE_RULES_VOTE_STATIC_H

#include "card_script.h"

#include <QStringList>

namespace rules
{

/**
 * A continuous static that gives its controller extra votes while voting (CR 701.38):
 * `S:Mode$ Continuous | Affected$ You | AdditionalVote$ <N>` (Brago's Representative). The extra votes are cast in a
 * row during the holder's own turn in the voting order. Only whole numbers N >= 1 for `Affected$ You` on the
 * battlefield, with no gate, are read. `AdditionalOptionalVote$` ("may vote an additional time", Ballot Broker) is
 * read the same way but each such vote is offered with a yes/no prompt; every other shape stays unsupported.
 */
struct VoteStatic
{
    int extraVotes = 0;    ///< `AdditionalVote$` N
    int optionalVotes = 0; ///< `AdditionalOptionalVote$` N: extra votes the holder may decline, one by one
    bool present = false;  ///< the line carries `AdditionalVote$` or `AdditionalOptionalVote$`
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Parses a `Mode$ Continuous` line that carries `AdditionalVote$`; `present` is false for any other line.
    static VoteStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
