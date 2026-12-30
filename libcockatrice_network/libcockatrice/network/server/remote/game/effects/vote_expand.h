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
// EachVote$ True (council's dilemma, secret council) runs a choice once for each vote cast for it, with that vote's
// voter as the remembered player (Forge's VoteEffect): the passes go in Choices$ order, each choice's votes in voting
// order, and the caller plans each pass the way it plans a RepeatEach iteration over that one player.
// CONTROL-VOTE: an active `ControlVote$ True` effect makes its controller answer every voter's prompt
// (voteResponderId). VoteMessage$ replaces the prompt's text, and VoteSubAbility$ is spliced in after the vote's
// branches.
//
// CARD-VOTE: with `VoteCard$` the vote is over cards instead of Choices$ SVars: each voter picks one card from the
// ValidSelector pool, judged as the effect's controller sees it ("you" is the controller, CR 701.38), the cards with
// the most votes are remembered for VoteSubAbility$ (all of a tie), and a voter with no card to vote for casts no
// vote. The caller gathers the pool and writes the memory (cardVote's poolOf / remember).
// VOTE-REVEAL: once every vote is in, the table is told who voted for what (spliceVoteReveal), in both open and
// secret votes; nothing is shown before that in a secret vote.
//
// ASSIGN-GROUP: AssignGroup puts every player in one of two groups instead of voting. The caster (only the caster)
// answers one PICK_MODE prompt per player ("<player>: friend or foe"), then each Choices$ SVar runs once per player
// assigned to it, in turn order, with that player remembered (the same pass a vote's EachVote plans). No votes are
// counted and nothing is stored: planning again reads the same answers.

#include "../../server.h"
#include "../../server_room.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_prompt.h"
#include "../server_vote_extra.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <functional>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/repeat_each.h>

namespace voteexpand
{

/// The voters of a `Defined$ Player` vote: every player still in the game, starting with @p caster and going on in
/// turn order (701.38a), which is seat order, backwards while turn order is reversed (as Server_Game::nextTurn walks).
inline QList<Server_Player *> votersFrom(Server_Player *caster, const QList<Server_Player *> &players)
{
    QList<Server_Player *> voters;
    if (Server_Game *game = caster ? caster->getGame() : nullptr) {
        for (int id : game->seatsFrom(caster->getPlayerId(), game->turnOrderStep())) {
            for (Server_Player *p : players) {
                if (p && p->getPlayerId() == id) {
                    voters.append(p);
                    break;
                }
            }
        }
    }
    for (Server_Player *p : players) {
        if (p && !voters.contains(p)) {
            voters.append(p);
        }
    }
    return voters;
}

/// CONTROL-VOTE: who answers @p voter's vote prompt. Normally the voter; while an active Effect carries a
/// `ControlVote$ True` static ("you choose how each player votes", Illusion of Choice) it is that effect's controller
/// (the "you" of its `Affected$ You`). The voter still votes: only the answer comes from someone else.
inline int voteResponderId(const Server_Player *caster, const Server_Player *voter)
{
    Server_Game *game = caster ? caster->getGame() : nullptr;
    const Server_Room *room = game ? game->getRoom() : nullptr;
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (library) {
        // The most recently resolved one (greatest timestamp) takes the votes; list order can't say (undo re-appends).
        const serverrules::EffectStaticSource *best = nullptr;
        const auto sources = serverrules::effectStaticSources(game, *library);
        for (const serverrules::EffectStaticSource &source : sources) {
            if (source.controller &&
                source.ability.param(QStringLiteral("ControlVote")).trimmed() == QLatin1String("True") &&
                source.ability.param(QStringLiteral("Affected")).trimmed() == QLatin1String("You") &&
                (!best || source.timestamp >= best->timestamp)) {
                best = &source;
            }
        }
        if (best) {
            return best->controller->getPlayerId();
        }
    }
    return voter->getPlayerId();
}

/// Names the voter in the prompt when someone else answers for them (ControlVote$), so the prompts can be told apart.
inline QString voteVoterPrefix(int responderId, const Server_Player *voter)
{
    if (!voter || responderId == voter->getPlayerId()) {
        return {};
    }
    return QStringLiteral("%1's vote: ").arg(QString::fromStdString(voter->getUserInfo()->name()));
}

/// The voters of a vote: every player from @p caster in turn order, narrowed by `Defined$` (Player: everyone,
/// Opponent: the others, You: the caster). Returns false when the form leaves nobody to vote (a refusal, recorded as
/// a gap when it has a source).
inline bool voteVoters(const rules::ScriptAbility &link,
                       const rules::CardFace &face,
                       Server_Player *caster,
                       const QList<Server_Player *> &players,
                       QList<Server_Player *> &voters,
                       bool &halted,
                       QString &refusal)
{
    voters = votersFrom(caster, players);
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
            gaplog::noteResolveGap(caster->getGame(), QStringLiteral("refused:resolve"), face.name, {}, link.api,
                                   refusal, QStringLiteral("resolve"));
            return false;
        }
    }
    return true;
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

/// @p link with each amount that reads `Votes` (or `SVar$Votes/<math>`) turned into the inline number @p count: the
/// votes the card of a `AmountFromVotes$` pass got.
inline rules::ScriptAbility withVotes(rules::ScriptAbility link, int count)
{
    const QString name = QStringLiteral("Votes");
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

/// VOTE-REVEAL: tells the table who voted for what once every vote is in, before the vote's branches run. Each
/// entry is "<voter>: <choice>" (as shown in an open vote's prompt), in voting order; it is base64-encoded so a
/// card or player name with a comma or an equals sign survives the marker param. A vote nobody cast a vote in
/// plans none.
inline void spliceVoteReveal(const QStringList &cast,
                             const std::function<void(const rules::ScriptAbility &)> &spliceLink)
{
    if (cast.isEmpty()) {
        return;
    }
    QStringList encoded;
    for (const QString &entry : cast) {
        encoded.append(QString::fromLatin1(entry.toUtf8().toBase64()));
    }
    spliceLink(rules::ScriptAbility::parse(QStringLiteral("DB$ VoteDone | VoteReveal$ %1").arg(encoded.join(','))));
}

/// VOTE-DONE: the marker link a finished vote plans after its branches: it notes who voted for what (@p voters and
/// @p keys are parallel, in voting order) for Mode$ Vote triggers. A vote nobody cast a vote in plans none.
inline void spliceVoteDone(const QList<int> &voters,
                           const QStringList &keys,
                           const std::function<void(const rules::ScriptAbility &)> &spliceLink)
{
    if (voters.isEmpty() || voters.size() != keys.size()) {
        return;
    }
    QStringList parts;
    for (int i = 0; i < voters.size(); ++i) {
        parts.append(QStringLiteral("%1=%2").arg(voters.at(i)).arg(keys.at(i)));
    }
    spliceLink(rules::ScriptAbility::parse(QStringLiteral("DB$ VoteDone | VoteResults$ %1").arg(parts.join(','))));
}

/// How many votes @p voter casts in their turn to vote: one, plus every mandatory extra vote, plus each optional extra
/// vote they accept (a yes/no PICK_MODE prompt per optional vote, asked before the first vote and answered by the
/// voter themself, even under ControlVote$; declining one skips the rest). Returns false when a prompt is pending (the
/// caller returns): planning again reads the same answers, so nothing is stored.
template <typename Ask>
bool voteCastCount(Server_Player *caster, Server_Player *voter, Ask &&ask, int &count, const QString &message = {})
{
    count = 1;
    Server_Game *game = caster->getGame();
    const rules::CardScriptLibrary *library =
        game && game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return true;
    }
    const serverrules::VoteExtras extras = serverrules::voteExtrasFor(game, *library, voter);
    count += extras.mandatory;
    for (int i = 0; i < extras.optional; ++i) {
        PromptSpec spec;
        spec.kind = PromptSpec::PickMode;
        // The voter decides whether to vote again; ControlVote$ only chooses how each vote is cast.
        spec.responderId = voter->getPlayerId();
        spec.text = (message.isEmpty() ? QString() : message + QStringLiteral(": ")) +
                    QStringLiteral("Vote an additional time?");
        PromptOption yes;
        yes.key = QStringLiteral("yes");
        yes.label = QStringLiteral("Yes");
        PromptOption no;
        no.key = QStringLiteral("no");
        no.label = QStringLiteral("No");
        spec.options = {yes, no};
        QStringList keys;
        if (!ask(spec, keys)) {
            return false;
        }
        if (keys.value(0) != QLatin1String("yes")) {
            break;
        }
        ++count;
    }
    return true;
}

/// The RepeatEach a choice of an EachVote$ vote is planned as, once per vote: over the voter, who is the remembered
/// player. @p svars carries `VoteNum` (as `Number$0`) when the vote stores its counts.
inline rules::RepeatEachPlan eachVotePlan(const QString &key, const QMap<QString, QString> &svars)
{
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse(
            QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ %1").arg(key)),
        svars);
}

/// One vote of an EachVote$ vote: @p voter cast it for the Choices$ SVar @p key. @p votes is that choice's vote count
/// for StoreVoteNum$ True (the branch's `VoteNum`), -1 otherwise.
struct VotePass
{
    Server_Player *voter = nullptr;
    QString key;
    int votes = 0;
};

/// Expands @p link when it is a Vote: asks each vote through @p ask, then hands each SVar link the votes pick to
/// @p splice. With EachVote$ True the votes go to @p splicePasses instead, one VotePass per vote. Returns false (doing
/// nothing) for any other API. On an unreadable choice it sets @p halted and
/// @p refusal; a missing answer stops through @p ask, as every other prompt of the resolve does.
template <typename Ask, typename Splice, typename SplicePasses>
bool splice(const rules::ScriptAbility &link,
            const rules::CardFace &face,
            Server_Player *caster,
            const QList<Server_Player *> &players,
            Ask &&ask,
            Splice &&spliceLink,
            SplicePasses &&splicePasses,
            bool &halted,
            QString &refusal)
{
    if (link.api != QLatin1String("Vote") && link.api != QLatin1String("AssignGroup")) {
        return false;
    }
    if (link.api == QLatin1String("Vote") && link.has(QStringLiteral("VoteCard"))) {
        return false; // CARD-VOTE: cardVote() runs a vote over cards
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
    QList<Server_Player *> voters;
    if (!voteVoters(link, face, caster, players, voters, halted, refusal)) {
        return true;
    }
    if (link.api == QLatin1String("AssignGroup")) {
        // ASSIGN-GROUP: the caster sorts every player into one group; each choice then runs once per player of its
        // group, with that player as the remembered one (the pass an EachVote$ vote plans).
        QList<QList<Server_Player *>> members(options.size());
        for (Server_Player *player : std::as_const(voters)) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = caster->getPlayerId();
            spec.text = QStringLiteral("%1: friend or foe").arg(QString::fromStdString(player->getUserInfo()->name()));
            spec.options = options;
            if (!ask(spec, keys)) {
                return true;
            }
            int picked = -1;
            for (int i = 0; i < options.size(); ++i) {
                if (options.at(i).key == keys.value(0)) {
                    picked = i;
                }
            }
            if (picked < 0) {
                halted = true;
                refusal = QStringLiteral("this group assignment can't be read; resolve it by hand");
                return true;
            }
            members[picked].append(player);
        }
        QList<VotePass> passes;
        for (int i = 0; i < options.size(); ++i) {
            // A choice that is itself a RepeatEach over the group is unwrapped: the pass runs its inner chain.
            const QString key = options.at(i).key;
            const QString pass = rules::assignGroupPassLink(rules::ScriptAbility::parse(face.svars.value(key)));
            for (Server_Player *player : std::as_const(members.at(i))) {
                passes.append(VotePass{player, pass.isEmpty() ? key : pass, -1});
            }
        }
        splicePasses(passes);
        return true;
    }
    const bool secret = link.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True");
    const bool storeVotes = link.param(QStringLiteral("StoreVoteNum")).trimmed() == QLatin1String("True");
    const bool eachVote = link.param(QStringLiteral("EachVote")).trimmed() == QLatin1String("True");
    const QString message = link.param(QStringLiteral("VoteMessage")).trimmed();
    if (eachVote) {
        // Every choice must plan as a pass over its voter before anyone votes, so a choice the server can't run for
        // each vote is refused up front rather than after all the votes were cast.
        QMap<QString, QString> svars = face.svars;
        if (storeVotes && !svars.contains(QStringLiteral("VoteNum"))) {
            svars.insert(QStringLiteral("VoteNum"), QStringLiteral("Number$0"));
        }
        for (const PromptOption &option : std::as_const(options)) {
            const rules::RepeatEachPlan plan = eachVotePlan(option.key, svars);
            if (!plan.isSupported() || plan.over != rules::RepeatEachPlan::Over::Players || plan.deferred) {
                halted = true;
                refusal = QStringLiteral("this vote's choice can't be run for each vote; resolve it by hand");
                gaplog::noteResolveGap(caster->getGame(), QStringLiteral("refused:resolve"), face.name, {}, link.api,
                                       plan.reasons.value(0, refusal), QStringLiteral("resolve"));
                return true;
            }
        }
    }
    QList<int> votes(options.size(), 0);
    QList<QList<Server_Player *>> votersOf(options.size()); // each choice's voters, in voting order
    QStringList cast;      // "<player>: <choice>", in voting order, shown to the later voters (open voting)
    QList<int> castVoters; // who voted, and for which Choices$ key, in voting order (VOTE-DONE)
    QStringList castKeys;
    for (Server_Player *voter : voters) {
        // ADDITIONAL-VOTE: a voter with extra votes casts them all in a row, during their own turn to vote.
        int castCount = 1;
        if (!voteCastCount(caster, voter, ask, castCount)) {
            return true;
        }
        for (int turn = 0; turn < castCount; ++turn) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = voteResponderId(caster, voter);
            spec.text = voteVoterPrefix(spec.responderId, voter) +
                        (message.isEmpty() ? QStringLiteral("Vote for one") : message);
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
                    votersOf[i].append(voter);
                    castVoters.append(voter->getPlayerId());
                    castKeys.append(options.at(i).key);
                    cast.append(QStringLiteral("%1: %2").arg(QString::fromStdString(voter->getUserInfo()->name()),
                                                             options.at(i).label));
                }
            }
        }
    }
    if (!cast.isEmpty()) {
        spliceVoteReveal(cast, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    QStringList winners;
    if (eachVote) {
        // EachVote$: each vote runs its choice once, with the voter remembered, in Choices$ order.
        QList<VotePass> passes;
        for (int i = 0; i < options.size(); ++i) {
            for (Server_Player *voter : std::as_const(votersOf.at(i))) {
                passes.append(VotePass{voter, options.at(i).key, storeVotes ? votes.at(i) : -1});
            }
        }
        splicePasses(passes);
        if (halted) {
            return true;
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
    if (!halted) {
        spliceVoteDone(castVoters, castKeys, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    return true;
}

/// CARD-VOTE: a `VoteCard$` vote. @p poolOf names, for one voter, the cards that voter may vote for (the selector is
/// judged as the effect's controller sees it, "you" being the controller, CR 701.38) and fills a refusal when a card
/// can't be judged; each voter picks one through @p ask. The cards with the most votes are handed to @p remember (with
/// `RememberVotedObjects$ True`, every card that got a vote, plus each one's count), then
/// the vote's `VoteSubAbility$` is spliced in. A voter with no card to vote for casts no vote. Returns false (doing
/// nothing) for any other link.
template <typename Ask, typename Splice, typename Pool, typename Remember>
bool cardVote(const rules::ScriptAbility &link,
              const rules::CardFace &face,
              Server_Player *caster,
              const QList<Server_Player *> &players,
              Ask &&ask,
              Splice &&spliceLink,
              Pool &&poolOf,
              Remember &&remember,
              bool &halted,
              QString &refusal)
{
    if (link.api != QLatin1String("Vote") || !link.has(QStringLiteral("VoteCard"))) {
        return false;
    }
    QList<Server_Player *> voters;
    if (!voteVoters(link, face, caster, players, voters, halted, refusal)) {
        return true;
    }
    const bool secret = link.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True");
    const QString message = link.param(QStringLiteral("VoteMessage")).trimmed();
    QList<Server_Card *> voted; // the cards that got a vote, in the order they were first voted for
    QHash<Server_Card *, int> votes;
    QStringList cast;      // "<player>: <card>", in voting order, shown to the later voters (open voting)
    QList<int> castVoters; // who voted, and for which card (zone owner and id), in voting order (VOTE-DONE)
    QStringList castKeys;
    for (Server_Player *voter : std::as_const(voters)) {
        {
            // A voter with no card to vote for casts no vote and is asked nothing.
            QList<Server_Card *> probe;
            if (!poolOf(voter, link, probe, refusal)) {
                halted = true;
                return true;
            }
            bool any = false;
            for (Server_Card *each : std::as_const(probe)) {
                any = any || (each && each->getZone() && each->getZone()->getPlayer());
            }
            if (!any) {
                continue;
            }
        }
        int castCount = 1;
        if (!voteCastCount(caster, voter, ask, castCount, message)) {
            return true;
        }
        for (int turn = 0; turn < castCount; ++turn) {
            QList<Server_Card *> pool;
            if (!poolOf(voter, link, pool, refusal)) {
                halted = true;
                return true;
            }
            QList<PromptOption> options;
            QHash<QString, Server_Card *> byKey;
            for (Server_Card *each : std::as_const(pool)) {
                if (!each || !each->getZone() || !each->getZone()->getPlayer()) {
                    continue;
                }
                PromptOption option;
                // The key is stable across a re-plan: the card's zone and id, never its position.
                option.key =
                    QStringLiteral("%1:%2").arg(each->getZone()->getPlayer()->getPlayerId()).arg(each->getId());
                option.label = effecthandlers::nameOf(each); // a face-down permanent is never named
                option.playerId = each->getZone()->getPlayer()->getPlayerId();
                option.zoneName = each->getZone()->getName();
                option.cardId = each->getId();
                options.append(option);
                byKey.insert(option.key, each);
            }
            if (options.isEmpty()) {
                break; // nothing this player may vote for
            }
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = voteResponderId(caster, voter);
            spec.text = voteVoterPrefix(spec.responderId, voter) +
                        (message.isEmpty() ? QStringLiteral("Vote for one") : message);
            if (!secret && !cast.isEmpty()) {
                spec.text += QStringLiteral(" (votes so far: %1)").arg(cast.join(QStringLiteral(", ")));
            }
            spec.options = options;
            QStringList keys;
            if (!ask(spec, keys)) {
                return true;
            }
            Server_Card *picked = byKey.value(keys.value(0), nullptr);
            if (!picked) {
                halted = true;
                refusal = QStringLiteral("that vote is no longer on the table; resolve it by hand");
                return true;
            }
            if (!votes.contains(picked)) {
                voted.append(picked);
            }
            ++votes[picked];
            castVoters.append(voter->getPlayerId());
            castKeys.append(keys.value(0));
            cast.append(QStringLiteral("%1: %2").arg(QString::fromStdString(voter->getUserInfo()->name()),
                                                     effecthandlers::nameOf(picked)));
        }
    }
    if (!cast.isEmpty()) {
        spliceVoteReveal(cast, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    int most = 0;
    for (int count : std::as_const(votes)) {
        most = qMax(most, count);
    }
    QList<Server_Card *> winners; // every card tied for the most votes, in voting order
    for (Server_Card *each : std::as_const(voted)) {
        if (votes.value(each) == most) {
            winners.append(each);
        }
    }
    if (link.param(QStringLiteral("RememberVotedObjects")).trimmed() == QLatin1String("True")) {
        // VOTE-COUNTS: every card that got a vote, in the order first voted for, with its count.
        QHash<const Server_Card *, int> counts;
        for (Server_Card *each : std::as_const(voted)) {
            counts.insert(each, votes.value(each));
        }
        remember(voted, counts);
    } else {
        remember(winners, QHash<const Server_Card *, int>());
    }
    const QString sub = link.param(QStringLiteral("VoteSubAbility")).trimmed();
    if (!sub.isEmpty()) {
        spliceLink(rules::ScriptAbility::parse(face.svars.value(sub)));
    }
    if (!halted) {
        spliceVoteDone(castVoters, castKeys, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    return true;
}

/// VOTE-PLAYER: a `VotePlayer$` vote. Each voter picks one player from @p players (`Player`: any player, `Other`:
/// any player but the voter) through @p ask, in voting order. The vote's result record, how many votes each player got
/// (player id -> count), goes to @p remember, which a RepeatEach over players with `AmountFromVotes$` reads as
/// `Votes`; then the vote's `VoteSubAbility$` is spliced in. A voter with nobody to vote for casts no vote. Returns
/// false (doing nothing) for any other link.
template <typename Ask, typename Splice, typename Remember>
bool playerVote(const rules::ScriptAbility &link,
                const rules::CardFace &face,
                Server_Player *caster,
                const QList<Server_Player *> &players,
                Ask &&ask,
                Splice &&spliceLink,
                Remember &&remember,
                bool &halted,
                QString &refusal)
{
    if (link.api != QLatin1String("Vote") || !link.has(QStringLiteral("VotePlayer"))) {
        return false;
    }
    QList<Server_Player *> voters;
    if (!voteVoters(link, face, caster, players, voters, halted, refusal)) {
        return true;
    }
    const bool others = link.param(QStringLiteral("VotePlayer")).trimmed() == QLatin1String("Other");
    const bool secret = link.param(QStringLiteral("Secretly")).trimmed() == QLatin1String("True");
    const QString message = link.param(QStringLiteral("VoteMessage")).trimmed();
    QHash<int, int> votes;
    QStringList cast;      // "<voter>: <player>", in voting order, shown to the later voters (open voting)
    QList<int> castVoters; // who voted, and for which player id, in voting order (VOTE-DONE)
    QStringList castKeys;
    for (Server_Player *voter : std::as_const(voters)) {
        bool anyone = false;
        for (Server_Player *each : players) {
            anyone = anyone || !(others && each == voter);
        }
        if (!anyone) {
            continue; // nobody this player may vote for
        }
        int castCount = 1;
        if (!voteCastCount(caster, voter, ask, castCount, message)) {
            return true;
        }
        for (int turn = 0; turn < castCount; ++turn) {
            QList<PromptOption> options;
            QHash<QString, Server_Player *> byKey;
            for (Server_Player *each : players) {
                if (others && each == voter) {
                    continue;
                }
                PromptOption option;
                option.key = QStringLiteral("p%1").arg(each->getPlayerId());
                option.label = QString::fromStdString(each->getUserInfo()->name());
                option.playerId = each->getPlayerId();
                options.append(option);
                byKey.insert(option.key, each);
            }
            if (options.isEmpty()) {
                break; // nobody this player may vote for
            }
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.responderId = voteResponderId(caster, voter);
            spec.text = voteVoterPrefix(spec.responderId, voter) +
                        (message.isEmpty() ? QStringLiteral("Vote for a player") : message);
            if (!secret && !cast.isEmpty()) {
                spec.text += QStringLiteral(" (votes so far: %1)").arg(cast.join(QStringLiteral(", ")));
            }
            spec.options = options;
            QStringList keys;
            if (!ask(spec, keys)) {
                return true;
            }
            Server_Player *picked = byKey.value(keys.value(0), nullptr);
            if (!picked) {
                halted = true;
                refusal = QStringLiteral("that vote can't be read; resolve it by hand");
                return true;
            }
            ++votes[picked->getPlayerId()];
            castVoters.append(voter->getPlayerId());
            castKeys.append(keys.value(0));
            cast.append(QStringLiteral("%1: %2").arg(QString::fromStdString(voter->getUserInfo()->name()),
                                                     QString::fromStdString(picked->getUserInfo()->name())));
        }
    }
    if (!cast.isEmpty()) {
        spliceVoteReveal(cast, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    remember(votes);
    const QString sub = link.param(QStringLiteral("VoteSubAbility")).trimmed();
    if (!sub.isEmpty()) {
        spliceLink(rules::ScriptAbility::parse(face.svars.value(sub)));
    }
    if (!halted) {
        spliceVoteDone(castVoters, castKeys, [&](const rules::ScriptAbility &marker) { spliceLink(marker); });
    }
    return true;
}

} // namespace voteexpand

#endif
