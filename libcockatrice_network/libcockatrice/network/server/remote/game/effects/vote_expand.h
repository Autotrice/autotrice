#ifndef COCKATRICE_EFFECTS_VOTE_EXPAND_H
#define COCKATRICE_EFFECTS_VOTE_EXPAND_H

// MINIGAMES: Vote ("Will of the council", "Council's dilemma" without vote counts). The resolver expands it while it
// plans the chain, the way GenericChoice is expanded: starting with the caster and going on in turn order, each player
// votes for one Choices$ SVar through a PICK_MODE prompt they answer. The SVar with the most votes is spliced in; when
// several tie for the most, VoteTiedAbility$ is spliced in instead if the link has one, otherwise each of them is, in
// Choices$ order (Forge's VoteEffect). The votes are prompt answers, so planning again reads the same votes and nothing
// is stored; undo reverts what the spliced chains did through their own steps. The rules side (which Vote links are
// supported) is the Vote row of script_support.cpp.
// Defined$ names who votes (Player: everyone; Opponent: the opponents; You). StoreVoteNum$ True: the branch spliced for
// a Choices$ SVar reads that choice's vote count as `VoteNum`; the number is inlined into the link's amounts
// (voteexpand::withVoteNum) so each branch keeps its own. The VoteTiedAbility$ branch has no count of its own.
// EachVote$ True runs every choice that got a vote (in Choices$ order) instead of only the most-voted one(s).
// VoteMessage$ replaces the prompt's text, and VoteSubAbility$ is spliced in after the vote's branches.

#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/card_script.h>

namespace voteexpand
{

/// The voters of a `Defined$ Player` vote: every player still in the game, starting with @p caster and going on in
/// turn order (701.38a), which is seat order, backwards while turn order is reversed (as Server_Game::nextTurn walks).
inline QList<Server_Player *> votersFrom(Server_Player *caster, const QList<Server_Player *> &players)
{
    QList<Server_Player *> seated;
    if (const Server_Game *game = caster->getGame()) {
        QList<int> seats = game->getSeatOrder();
        if (game->isTurnOrderReversed()) {
            std::reverse(seats.begin(), seats.end());
        }
        for (int id : seats) {
            for (Server_Player *p : players) {
                if (p->getPlayerId() == id) {
                    seated.append(p);
                }
            }
        }
    }
    for (Server_Player *p : players) {
        if (!seated.contains(p)) {
            seated.append(p);
        }
    }
    QList<Server_Player *> voters;
    const int start = qMax(0, int(seated.indexOf(caster)));
    for (int i = 0; i < seated.size(); ++i) {
        voters.append(seated.at((start + i) % seated.size()));
    }
    return voters;
}

/// @p link with each amount that reads `VoteNum` (or `SVar$VoteNum/<math>`) turned into the inline number @p count.
inline rules::ScriptAbility withVoteNum(rules::ScriptAbility link, int count)
{
    const QString name = QStringLiteral("VoteNum");
    const QString number = QStringLiteral("Number$%1").arg(count);
    for (auto &param : link.params) {
        const QString value = param.second.trimmed();
        if (value == name) {
            param.second = number;
        } else if (value.startsWith(QStringLiteral("SVar$") + name) &&
                   (value.size() == 5 + name.size() || value.at(5 + name.size()) == QLatin1Char('/'))) {
            param.second = number + value.mid(5 + name.size());
        }
    }
    return link;
}

/// Expands @p link when it is a Vote: asks each vote through @p ask, then hands each SVar link the votes pick to
/// @p splice. Returns false (doing nothing) for any other API. On an unreadable choice it sets @p halted and
/// @p refusal; a missing answer stops through @p ask, as every other prompt of the resolve does.
template <typename Ask, typename Splice>
bool splice(const rules::ScriptAbility &link,
            const rules::CardFace &face,
            Server_Player *caster,
            const QList<Server_Player *> &players,
            Ask &&ask,
            Splice &&spliceLink,
            bool &halted,
            QString &refusal)
{
    if (link.api != QLatin1String("Vote")) {
        return false;
    }
    QStringList keys;
    QList<PromptOption> options;
    for (const QString &name : link.param(QStringLiteral("Choices")).split(',', Qt::SkipEmptyParts)) {
        const QString key = name.trimmed();
        const rules::ScriptAbility choice = rules::ScriptAbility::parse(face.svars.value(key));
        if (!choice.isValid()) {
            halted = true;
            refusal = QStringLiteral("this vote's choices can't be read; resolve it by hand");
            return true;
        }
        PromptOption option;
        option.key = key;
        option.label = choice.param(QStringLiteral("SpellDescription"), key);
        options.append(option);
    }
    QList<Server_Player *> voters = votersFrom(caster, players);
    const QString who = link.param(QStringLiteral("Defined")).trimmed();
    if (!who.isEmpty() && who != QLatin1String("Player")) {
        // Defined$ Opponent (every player but the caster) or You, the forms the rules side accepts.
        const bool youOnly = who == QLatin1String("You");
        voters.erase(std::remove_if(voters.begin(), voters.end(),
                                    [&](Server_Player *p) { return youOnly ? p != caster : p == caster; }),
                     voters.end());
        if (voters.isEmpty()) {
            halted = true;
            refusal = QStringLiteral("nobody can vote here; resolve it by hand");
            gaplog::recordGap(caster->getGame(), QStringLiteral("refused:resolve"), face.name, {}, link.api, refusal,
                              QStringLiteral("resolve"));
            return true;
        }
    }
    const bool secret = link.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True");
    const bool storeVotes = link.param(QStringLiteral("StoreVoteNum")).trimmed() == QLatin1String("True");
    const bool eachVote = link.param(QStringLiteral("EachVote")).trimmed() == QLatin1String("True");
    const QString message = link.param(QStringLiteral("VoteMessage")).trimmed();
    QList<int> votes(options.size(), 0);
    QStringList cast; // "<player>: <choice>", in voting order, shown to the later voters (open voting)
    for (Server_Player *voter : voters) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        spec.responderId = voter->getPlayerId();
        spec.text = message.isEmpty() ? QStringLiteral("Vote for one") : message;
        if (!secret && !cast.isEmpty()) {
            spec.text += QStringLiteral(" (votes so far: %1)").arg(cast.join(QStringLiteral(", ")));
        }
        spec.options = options;
        if (!ask(spec, keys)) {
            return true;
        }
        for (int i = 0; i < options.size(); ++i) {
            if (options.at(i).key == keys.value(0)) {
                ++votes[i];
                cast.append(QStringLiteral("%1: %2").arg(QString::fromStdString(voter->getUserInfo()->name()),
                                                         options.at(i).label));
            }
        }
    }
    QStringList winners;
    if (eachVote) {
        // EachVote$: every choice that got a vote runs, in Choices$ order (a council's dilemma).
        for (int i = 0; i < options.size(); ++i) {
            if (votes.at(i) > 0) {
                winners.append(options.at(i).key);
            }
        }
    } else {
        int most = 0;
        for (int count : votes) {
            most = qMax(most, count);
        }
        for (int i = 0; i < options.size(); ++i) {
            if (most > 0 && votes.at(i) == most) {
                winners.append(options.at(i).key);
            }
        }
    }
    const QString tied = link.param(QStringLiteral("VoteTiedAbility")).trimmed();
    if (!eachVote && winners.size() > 1 && !tied.isEmpty()) {
        winners = QStringList{tied};
    }
    for (const QString &winner : winners) {
        rules::ScriptAbility branch = rules::ScriptAbility::parse(face.svars.value(winner));
        for (int i = 0; storeVotes && i < options.size(); ++i) {
            if (options.at(i).key == winner) {
                branch = withVoteNum(branch, votes.at(i));
            }
        }
        spliceLink(branch);
        if (halted) {
            return true;
        }
    }
    // VoteSubAbility$ runs after the vote's branches.
    const QString sub = link.param(QStringLiteral("VoteSubAbility")).trimmed();
    if (!sub.isEmpty()) {
        spliceLink(rules::ScriptAbility::parse(face.svars.value(sub)));
    }
    return true;
}

} // namespace voteexpand

#endif
