// ControlPlayer: the resolve side. The support side is in libcockatrice/rules/effects/gain_control.cpp.
//
// The caster controls the targeted player's next turn (CR 722). The effect only records who waits for that turn
// (TurnService::setPendingTurnControl); TurnService::setActivePlayer starts and ends the control. Undo puts back
// whatever was waiting before, and is refused once the controlled turn has started or a later effect replaced it.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <QStringList>
#include <libcockatrice/rules/link_specs/control_player_link_spec.h>

namespace
{

const QString kFamily = QStringLiteral("ControlPlayer");

class ControlPlayerEffect : public PlannedEffect
{
public:
    ControlPlayerEffect(Server_Game *_game, int _playerId, int _controllerId, bool _combatOnly)
        : game(_game), playerId(_playerId), controllerId(_controllerId), combatOnly(_combatOnly)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ResolveUndoStep step = effecthandlers::handlerStep(kFamily, playerId, -1);
        step.data.insert(QStringLiteral("previousController"), game->turn().pendingTurnController(playerId));
        step.data.insert(QStringLiteral("previousSerial"), game->turn().pendingTurnControlSerial(playerId));
        step.data.insert(QStringLiteral("previousCombatOnly"), game->turn().pendingTurnControlCombatOnly(playerId));
        step.data.insert(QStringLiteral("serial"),
                         game->turn().setPendingTurnControl(playerId, controllerId, combatOnly));
        undoSteps.append(step);
    }

private:
    Server_Game *game;
    int playerId;
    int controllerId;
    bool combatOnly;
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

    /// `ParentTarget` is the player the earlier targeted link chose (ctx.parentTargets), not this link's own target
    /// (ctx.targetPlayer, which the shared resolver reads); every other word goes through the shared resolver.
    static QString resolveNamed(const QString &word, const EffectPlanContext &ctx, QList<Server_Player *> &out)
    {
        if (word == QLatin1String("ParentTarget")) {
            for (const EffectTarget &each : ctx.parentTargets) {
                if (each.player) {
                    out.append(each.player);
                }
            }
            if (out.size() != 1) {
                return QStringLiteral("ParentTarget needs one player chosen by an earlier link");
            }
            return {};
        }
        return definedresolver::resolvePlayers(rules::PlayerSpec::parse(word), ctx, out);
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster) {
            return QStringLiteral("%1 needs a player target").arg(link.api);
        }
        // T8-724b: the controlled player is the target or `Defined$`; `Controller$` names who plays its turn (the
        // caster when absent). Both are read now, so a later link's `ParentTarget` / `Player.Chosen` is this one's.
        QList<Server_Player *> subjects;
        if (rules::ControlPlayerLinkSpec(link).hasDefined()) {
            if (const QString reason =
                    resolveNamed(rules::ControlPlayerLinkSpec(link).defined().trimmed(), ctx, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else if (ctx.targeted && ctx.targetPlayer) {
            subjects.append(ctx.targetPlayer);
        }
        if (subjects.size() != 1) {
            return QStringLiteral("%1 needs one player to control").arg(link.api);
        }
        Server_Player *controller = ctx.caster;
        if (rules::ControlPlayerLinkSpec(link).hasController()) {
            QList<Server_Player *> controllers;
            if (const QString reason =
                    resolveNamed(rules::ControlPlayerLinkSpec(link).controller().trimmed(), ctx, controllers);
                !reason.isEmpty()) {
                return reason;
            }
            if (controllers.size() != 1) {
                return QStringLiteral("%1 needs one controlling player").arg(link.api);
            }
            controller = controllers.first();
        }
        const bool combatOnly = rules::ControlPlayerLinkSpec(link).combat().trimmed() == QLatin1String("True");
        out.effects.append(std::make_shared<ControlPlayerEffect>(ctx.game, subjects.first()->getPlayerId(),
                                                                 controller->getPlayerId(), combatOnly));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (game->turn().pendingTurnControlSerial(step.playerId) != step.data.value(QStringLiteral("serial")).toInt()) {
            return QStringLiteral("the controlled turn has already started, or another effect has replaced this one");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->turn().restorePendingTurnControl(step.playerId,
                                               step.data.value(QStringLiteral("previousController")).toInt(),
                                               step.data.value(QStringLiteral("previousSerial")).toInt(),
                                               step.data.value(QStringLiteral("previousCombatOnly")).toBool());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeControlPlayerHandler()
{
    return std::make_shared<ControlPlayerHandler>();
}
