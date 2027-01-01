// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_VOTE_LINK_SPEC_H
#define COCKATRICE_RULES_VOTE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the vote code reads from a link. Each has its absent-param default: an empty string, or false.
class VoteLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString eachVote(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EachVote"), fallback);
    }

    [[nodiscard]] QString rememberVotedObjects(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberVotedObjects"), fallback);
    }

    [[nodiscard]] QString secretly(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Secretly"), fallback);
    }

    [[nodiscard]] QString storeVoteNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StoreVoteNum"), fallback);
    }

    [[nodiscard]] bool hasVoteCard() const
    {
        return link.has(QStringLiteral("VoteCard"));
    }

    [[nodiscard]] QString voteMessage(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteMessage"), fallback);
    }

    [[nodiscard]] bool hasVotePlayer() const
    {
        return link.has(QStringLiteral("VotePlayer"));
    }

    [[nodiscard]] QString votePlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VotePlayer"), fallback);
    }

    [[nodiscard]] QString voteSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteSubAbility"), fallback);
    }

    [[nodiscard]] QString voteTiedAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("VoteTiedAbility"), fallback);
    }

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString controlVote(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ControlVote"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_VOTE_LINK_SPEC_H
