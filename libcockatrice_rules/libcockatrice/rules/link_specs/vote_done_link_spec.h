// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_VOTE_DONE_LINK_SPEC_H
#define COCKATRICE_RULES_VOTE_DONE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the vote done code reads from a link. Each has its absent-param default: an empty string, or false.
class VoteDoneLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString voteResults(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteResults"), fallback);
    }

    [[nodiscard]] QString voteReveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteReveal"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_VOTE_DONE_LINK_SPEC_H
