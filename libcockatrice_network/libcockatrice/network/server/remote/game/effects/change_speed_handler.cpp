// ChangeSpeed: the resolve side. The support side is the ChangeSpeed check in libcockatrice/rules/effect_registry.cpp.
//
// CR 702.179: `Mode$ Increase` raises each named player's speed by one (a player with no speed starts at 1), `Mode$
// Decrease` lowers it by one but never below 1 (a player with no speed is left alone). Speed stays within 0..4. Undo
// puts each player's speed back.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/change_speed_link_spec.h>
#include <libcockatrice/rules/player_spec.h>

namespace
{

const QString kFamily = QStringLiteral("ChangeSpeed");

class ChangeSpeedEffect : public PlannedEffect
{
public:
    struct Change
    {
        Server_Player *player;
        int before;
        int after;
    };

    explicit ChangeSpeedEffect(QList<Change> _changes) : changes(std::move(_changes))
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Change &change : changes) {
            change.player->setSpeed(change.after, ges);
            ResolveUndoStep step;
            step.kind = ResolveUndoStep::Handler;
            step.handler = kFamily;
            step.data.insert(QStringLiteral("player"), change.player->getPlayerId());
            step.data.insert(QStringLiteral("before"), change.before);
            step.data.insert(QStringLiteral("after"), change.after);
            undoSteps.append(step);
        }
    }

private:
    QList<Change> changes;
};

Server_Player *playerOf(Server_Game *game, const ResolveUndoStep &step)
{
    return qobject_cast<Server_Player *>(game->getPlayers().value(step.data.value(QStringLiteral("player")).toInt()));
}

class ChangeSpeedHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("ChangeSpeed")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.game || !ctx.caster) {
            return QStringLiteral("nobody is resolving this; change the speed by hand");
        }
        const QString mode = rules::ChangeSpeedLinkSpec(link).mode().trimmed();
        const bool increase = mode == QLatin1String("Increase");
        if (!increase && mode != QLatin1String("Decrease")) {
            return QStringLiteral("ChangeSpeed Mode$ %1 is not resolved by the server yet").arg(mode);
        }
        QList<Server_Player *> players;
        const QString who = rules::ChangeSpeedLinkSpec(link).defined(QStringLiteral("You")).trimmed();
        if (const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(who), ctx, players);
            !reason.isEmpty()) {
            return reason;
        }
        QList<ChangeSpeedEffect::Change> changes;
        for (Server_Player *player : players) {
            const int before = player->getSpeed();
            int after = before;
            if (increase) {
                after = qMin(Server_Player::MAX_SPEED, qMax(1, before + 1));
            } else if (before > 1) {
                after = before - 1;
            }
            if (after != before) {
                changes.append({player, before, after});
            }
        }
        if (!changes.isEmpty()) {
            out.effects.append(std::make_shared<ChangeSpeedEffect>(changes));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        const Server_Player *player = playerOf(game, step);
        if (!player || player->getSpeed() != step.data.value(QStringLiteral("after")).toInt()) {
            return QStringLiteral("a player's speed has changed since the resolve");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (Server_Player *player = playerOf(game, step)) {
            player->setSpeed(step.data.value(QStringLiteral("before")).toInt(), ges);
        }
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeChangeSpeedHandler()
{
    return std::make_shared<ChangeSpeedHandler>();
}
