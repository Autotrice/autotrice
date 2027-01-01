// DayTime: the resolve side. The support side is libcockatrice/rules/effects/day_time.cpp.
//
// "It becomes day" / "it becomes night" (CR 730): one game-wide day/night state, changed through
// Server_Game::changeDayTime, which also notes a Mode$ DayTimeChanges event for the triggers that watch it and
// records the ResolveUndoStep::DayTime that puts the state back (the enter-day-time replacement records the same one).

#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_specs/day_time_link_spec.h>

namespace
{

const QString kFamily = QStringLiteral("DayTime");

class DayTimeEffect : public PlannedEffect
{
public:
    DayTimeEffect(Server_Game *_game, Server_Game::DayTime _after, int _casterId)
        : game(_game), after(_after), casterId(_casterId)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        // The Daybound/Nightbound permanents turn with the change, as one step with it.
        game->changeDayTime(after, casterId, ges, &undoSteps, true);
    }

private:
    Server_Game *game;
    Server_Game::DayTime after;
    int casterId;
};

class DayTimeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("DayTime")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.game || !ctx.caster) {
            return QStringLiteral("nobody is resolving this; change the time of day by hand");
        }
        const Server_Game::DayTime before = ctx.game->getDayTime();
        const QString value = rules::DayTimeLinkSpec(link).value().trimmed();
        Server_Game::DayTime after = before;
        if (value == QLatin1String("Day")) {
            after = Server_Game::DayTime::Day;
        } else if (value == QLatin1String("Night")) {
            after = Server_Game::DayTime::Night;
        } else if (value == QLatin1String("Switch")) {
            // "If it's night, it becomes day. Otherwise, it becomes night."
            after = before == Server_Game::DayTime::Night ? Server_Game::DayTime::Day : Server_Game::DayTime::Night;
        } else {
            return QStringLiteral("DayTime Value$ %1 is not resolved by the server yet").arg(value);
        }
        if (after != before) {
            out.effects.append(std::make_shared<DayTimeEffect>(ctx.game, after, ctx.caster->getPlayerId()));
        }
        return {};
    }

    // The change is recorded as a ResolveUndoStep::DayTime by Server_Game::changeDayTime, so no Handler step of this
    // family exists to check or undo.
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDayTimeHandler()
{
    return std::make_shared<DayTimeHandler>();
}
