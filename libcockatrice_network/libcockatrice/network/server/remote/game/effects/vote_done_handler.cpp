// VoteDone: the resolve side of the markers a vote plans (voteexpand). The support side is the VoteDone row of
// script_support.cpp. A finished vote splices two markers, both changing nothing on the board:
// - `VoteDone | VoteReveal$ ...` before its branches tells the table who voted for what, in both open and secret votes
//   (a plain table line, as RevealNumbersNotice in choose_handler.cpp does for secretly chosen numbers; nothing is
//   shown before every vote is in);
// - `VoteDone | VoteResults$ ...` after its branches notes that the players finished voting (who voted for what), for
//   the cards that watch it (Mode$ Vote: Erestor of the Council, Grudge Keeper, Model of Unity).

#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QByteArray>
#include <QDebug>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/vote_done_link_spec.h>

namespace
{

/// VOTE-REVEAL: tells every player the votes cast (a plain table line; nothing to undo).
class RevealVotesNotice : public PlannedEffect
{
public:
    RevealVotesNotice(int _playerId, QString _message) : playerId(_playerId), message(std::move(_message))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &) override
    {
        Event_GameSay event;
        event.set_message(message.toStdString());
        ges.enqueueGameEvent(event, playerId);
    }

private:
    int playerId;
    QString message;
};

class VoteDoneEffect : public PlannedEffect
{
public:
    VoteDoneEffect(Server_Game *_game, QList<int> _voters, QStringList _choices)
        : game(_game), voters(std::move(_voters)), choices(std::move(_choices))
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        // A trigger event is not board state: an undone resolve drops the offers it made, so there is no step.
        game->noteVoteFinished(voters, choices);
    }

private:
    Server_Game *game;
    QList<int> voters;
    QStringList choices;
};

class VoteDoneHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("VoteDone");
    }

    QStringList apis() const override
    {
        return {QStringLiteral("VoteDone")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // VOTE-REVEAL: the vote's entries ("<voter>: <choice>"), base64-encoded and comma-separated, written by
        // voteexpand once every vote is in.
        const QString reveal = rules::VoteDoneLinkSpec(link).voteReveal();
        if (!reveal.isEmpty() && ctx.game) {
            QStringList votes;
            for (const QString &part : reveal.split(',', Qt::SkipEmptyParts)) {
                const QString entry = QString::fromUtf8(QByteArray::fromBase64(part.toLatin1()));
                if (!entry.isEmpty()) {
                    votes.append(entry);
                }
            }
            if (!votes.isEmpty()) {
                const QString source = ctx.spell ? effecthandlers::nameOf(ctx.spell) : ctx.sourceLabel();
                const QString list = votes.join(QStringLiteral(", "));
                const QString message = source.isEmpty() ? QStringLiteral("The votes are %1.").arg(list)
                                                         : QStringLiteral("%1: the votes are %2.").arg(source, list);
                out.effects.append(
                    std::make_shared<RevealVotesNotice>(ctx.caster ? ctx.caster->getPlayerId() : -1, message));
            }
        }
        // VoteResults$ "<playerId>=<key>,..." ("|" would end the param) in voting order, written by voteexpand.
        QList<int> voters;
        QStringList choices;
        for (const QString &part : rules::VoteDoneLinkSpec(link).voteResults().split(',', Qt::SkipEmptyParts)) {
            const QStringList f = part.split('=');
            bool ok = false;
            const int id = f.value(0).toInt(&ok);
            if (f.size() != 2 || !ok) {
                return QStringLiteral("this vote's result can't be read; resolve it by hand");
            }
            voters.append(id);
            choices.append(f.at(1));
        }
        if (ctx.game && !voters.isEmpty()) {
            out.effects.append(std::make_shared<VoteDoneEffect>(ctx.game, voters, choices));
        }
        return {};
    }

    // No undo step is ever recorded: the note is a trigger event, and an undone resolve drops the offers it made.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeVoteDoneHandler()
{
    return std::make_shared<VoteDoneHandler>();
}
