// DayTime: the resolve side. The support side is libcockatrice/rules/effects/day_time.cpp.
//
// "It becomes day" / "it becomes night" (CR 730): one game-wide day/night state, changed through
// Server_Game::changeDayTime, which also notes a Mode$ DayTimeChanges event for the triggers that watch it and
// records the ResolveUndoStep::DayTime that puts the state back (the enter-day-time replacement records the same one).

#include "../effect_handler.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/day_time_spec.h>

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
        const std::shared_ptr<const rules::DayTimeSpec> dayTimeSpec = rules::DayTimeSpec::cached(link);
        Server_Game::DayTime after = before;
        switch (dayTimeSpec->value) {
            case rules::DayTimeSpec::Value::Day:
                after = Server_Game::DayTime::Day;
                break;
            case rules::DayTimeSpec::Value::Night:
                after = Server_Game::DayTime::Night;
                break;
            case rules::DayTimeSpec::Value::Switch:
                // "If it's night, it becomes day. Otherwise, it becomes night."
                after = before == Server_Game::DayTime::Night ? Server_Game::DayTime::Day : Server_Game::DayTime::Night;
                break;
            case rules::DayTimeSpec::Value::Invalid:
                return QStringLiteral("DayTime Value$ %1 is not resolved by the server yet").arg(dayTimeSpec->rawValue);
        }
        if (after != before) {
            out.effects.append(std::make_shared<DayTimeEffect>(ctx.game, after, ctx.caster->getPlayerId()));
        }
        return {};
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDayTimeHandler()
{
    return std::make_shared<DayTimeHandler>();
}
