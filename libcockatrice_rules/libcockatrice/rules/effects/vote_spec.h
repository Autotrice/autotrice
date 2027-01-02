// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_VOTE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_VOTE_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `Vote` / `AssignGroup` link (and its static/choice lines) read by `vote_expand.h`.
struct VoteSpec
{
    QStringList choices;
    QString defined;
    bool eachVote = false;
    bool rememberVotedObjects = false;
    bool secretly = false;
    bool storeVoteNum = false;
    bool hasVoteCard = false;
    QString voteMessage;
    bool hasVotePlayer = false;
    QString votePlayer;
    QString voteSubAbility;
    QString voteTiedAbility;
    QString affected;
    QString controlVote;
    bool hasSpellDescription = false;
    QString spellDescriptionRaw;

    [[nodiscard]] QString spellDescriptionOr(const QString &fallback) const
    {
        return hasSpellDescription ? spellDescriptionRaw : fallback;
    }

    static VoteSpec parse(const ScriptAbility &ability)
    {
        VoteSpec spec;
        spec.choices = splitTrimmed(ability.param(QStringLiteral("Choices")), QLatin1Char(','));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.eachVote = ability.param(QStringLiteral("EachVote")).trimmed() == QLatin1String("True");
        spec.rememberVotedObjects =
            ability.param(QStringLiteral("RememberVotedObjects")).trimmed() == QLatin1String("True");
        spec.secretly = ability.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True");
        spec.storeVoteNum = ability.param(QStringLiteral("StoreVoteNum")).trimmed() == QLatin1String("True");
        spec.hasVoteCard = ability.has(QStringLiteral("VoteCard"));
        spec.voteMessage = ability.param(QStringLiteral("VoteMessage")).trimmed();
        spec.hasVotePlayer = ability.has(QStringLiteral("VotePlayer"));
        spec.votePlayer = ability.param(QStringLiteral("VotePlayer")).trimmed();
        spec.voteSubAbility = ability.param(QStringLiteral("VoteSubAbility")).trimmed();
        spec.voteTiedAbility = ability.param(QStringLiteral("VoteTiedAbility")).trimmed();
        spec.affected = ability.param(QStringLiteral("Affected")).trimmed();
        spec.controlVote = ability.param(QStringLiteral("ControlVote")).trimmed();
        spec.hasSpellDescription = ability.has(QStringLiteral("SpellDescription"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        return spec;
    }

    static std::shared_ptr<const VoteSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<VoteSpec>(ability, &VoteSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_VOTE_SPEC_H
