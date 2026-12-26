// ControlPlayer: the resolve side. The support side is in libcockatrice/rules/effects/gain_control.cpp.
//
// The caster controls the targeted player's next turn (CR 722). The effect only records who waits for that turn
// (Server_Game::setPendingTurnControl); Server_Game::setActivePlayer starts and ends the control. Undo puts back
// whatever was waiting before, and is refused once the controlled turn has started or a later effect replaced it.

#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QStringList>

namespace
{

const QString kFamily = QStringLiteral("ControlPlayer");

class ControlPlayerEffect : public PlannedEffect
{
public:
    ControlPlayerEffect(Server_Game *_game, int _playerId, int _controllerId)
        : game(_game), playerId(_playerId), controllerId(_controllerId)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = kFamily;
        step.playerId = playerId;
        step.data.insert(QStringLiteral("previousController"), game->pendingTurnController(playerId));
        step.data.insert(QStringLiteral("previousSerial"), game->pendingTurnControlSerial(playerId));
        step.data.insert(QStringLiteral("serial"), game->setPendingTurnControl(playerId, controllerId));
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    int playerId;
    int controllerId;
};

class ControlPlayerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {kFamily};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.targeted || !ctx.targetPlayer || !ctx.caster) {
            return QStringLiteral("%1 needs a player target").arg(link.api);
        }
        out.effects.append(std::make_shared<ControlPlayerEffect>(ctx.game, ctx.targetPlayer->getPlayerId(),
                                                                 ctx.caster->getPlayerId()));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (game->pendingTurnControlSerial(step.playerId) != step.data.value(QStringLiteral("serial")).toInt()) {
            return QStringLiteral("the controlled turn has already started, or another effect has replaced this one");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->restorePendingTurnControl(step.playerId, step.data.value(QStringLiteral("previousController")).toInt(),
                                        step.data.value(QStringLiteral("previousSerial")).toInt());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeControlPlayerHandler()
{
    return std::make_shared<ControlPlayerHandler>();
}
