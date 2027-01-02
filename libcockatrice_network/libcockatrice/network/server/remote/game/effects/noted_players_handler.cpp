// NotedPlayers: the resolve side of Bookkeeping's `NoteCards$ Self | NoteCardsFor$ <name>` and `ClearNotedCardsFor$`.
//
// The noted players live in the game's rules state (Server_Game::notedPlayers). The resolver plans a note or a clear as
// a step, so nothing changes while the chain is only planned (a paused pick's dry run, a refused later link) and the
// step's undo puts the old set back. It has no API of its own: the resolver builds the effect directly.

#include "../effect_handler.h"
#include "../server_game.h"

namespace
{

const QString kFamily = QStringLiteral("NotedPlayers");

class NotedPlayersEffect : public PlannedEffect
{
public:
    NotedPlayersEffect(Server_Game *_game, QString _name, QList<int> _noted, bool _clear)
        : game(_game), name(std::move(_name)), noted(std::move(_noted)), clear(_clear)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &) override
    {
        if (clear) {
            game->clearNotedPlayers(name);
        }
        for (const int id : noted) {
            game->notePlayer(name, id);
        }
    }

private:
    Server_Game *game;
    QString name;
    QList<int> noted;
    bool clear;
};

class NotedPlayersHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &, EffectPlan &) const override
    {
        return QStringLiteral("noted players are planned by the resolver itself");
    }
};

} // namespace

std::shared_ptr<PlannedEffect>
effecthandlers::makeNotedPlayersEffect(Server_Game *game, const QString &name, const QList<int> &playerIds, bool clear)
{
    return std::make_shared<NotedPlayersEffect>(game, name, playerIds, clear);
}

std::shared_ptr<const EffectHandler> effecthandlers::makeNotedPlayersHandler()
{
    return std::make_shared<NotedPlayersHandler>();
}
