// VoteDone: the resolve side of the marker a vote plans after its branches (voteexpand). The support side is the
// VoteDone row of script_support.cpp. It changes nothing on the board: it notes that the players finished voting (who
// voted for what), for the cards that watch it (Mode$ Vote: Erestor of the Council, Grudge Keeper, Model of Unity).

#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QDebug>
#include <libcockatrice/rules/card_script.h>

namespace
{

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
        // VoteResults$ "<playerId>=<key>,..." ("|" would end the param) in voting order, written by voteexpand.
        QList<int> voters;
        QStringList choices;
        for (const QString &part : link.param(QStringLiteral("VoteResults")).split(',', Qt::SkipEmptyParts)) {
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
