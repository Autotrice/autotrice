// NotedPlayers: the resolve side of Bookkeeping's `NoteCards$ Self | NoteCardsFor$ <name>` and `ClearNotedCardsFor$`.
//
// The noted players live in the game's rules state (Server_Game::notedPlayers). The resolver plans a note or a clear as
// a step, so nothing changes while the chain is only planned (a paused pick's dry run, a refused later link) and the
// step's undo puts the old set back. It has no API of its own: the resolver builds the effect directly.

#include "../effect_handler.h"
#include "../server_game.h"

#include <QSet>
#include <QVariantList>
#include <algorithm>

namespace
{

const QString kFamily = QStringLiteral("NotedPlayers");
const QString kName = QStringLiteral("name");
const QString kBefore = QStringLiteral("before");
const QString kAfter = QStringLiteral("after");

QVariantList idList(const QSet<int> &ids)
{
    QList<int> sorted = ids.values();
    std::sort(sorted.begin(), sorted.end());
    QVariantList out;
    for (const int id : sorted) {
        out.append(id);
    }
    return out;
}

QSet<int> idSet(const QVariant &list)
{
    QSet<int> out;
    for (const QVariant &each : list.toList()) {
        out.insert(each.toInt());
    }
    return out;
}

class NotedPlayersEffect : public PlannedEffect
{
public:
    NotedPlayersEffect(Server_Game *_game, QString _name, QList<int> _noted, bool _clear)
        : game(_game), name(std::move(_name)), noted(std::move(_noted)), clear(_clear)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        const QSet<int> before = game->notedPlayers(name);
        if (clear) {
            game->clearNotedPlayers(name);
        }
        for (const int id : noted) {
            game->notePlayer(name, id);
        }
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.data.insert(kName, name);
        step.data.insert(kBefore, idList(before));
        step.data.insert(kAfter, idList(game->notedPlayers(name)));
        undoSteps.append(step);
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

    // checkUndo runs for every step before any undo, so the set at that point is the final post-resolve state, not this
    // step's "after". Steps of one resolve (a note then a clear, or the same name for several players) would never
    // match; undo restores the recorded "before" in reverse order, so there is nothing to verify here.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        const QString name = step.data.value(kName).toString();
        game->clearNotedPlayers(name);
        for (const int id : idSet(step.data.value(kBefore))) {
            game->notePlayer(name, id);
        }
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
