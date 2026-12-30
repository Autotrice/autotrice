// Fog: the resolve side. The support side is libcockatrice/rules/effects/fog.cpp.
//
// "Prevent all combat damage that would be dealt this turn." The effect is one game-wide EndOfTurnBuff with combatFog
// set (card id -1, keyed to the caster), so it is dropped with the other end-of-turn buffs when the turn ends and
// undone by removing it. CombatResolver::deal (server_combat.cpp) reads it: while one is present, no combat damage is
// dealt, and the players are told it was prevented. Damage from spells and abilities is not combat damage and is not
// stopped.

#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>

namespace
{

const QString kFamily = QStringLiteral("Fog");

class FogEffect : public PlannedEffect
{
public:
    FogEffect(Server_Game *_game, int _casterId, const QString &_sourceName)
        : game(_game), casterId(_casterId), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = casterId;
        buff.targetCardId = -1;
        buff.combatFog = true;
        buff.sourceName = sourceName;
        effecthandlers::addBuffsWithUndo(game, {buff}, kFamily, undoSteps);
    }

private:
    Server_Game *game;
    int casterId;
    QString sourceName;
};

class FogHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Fog")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster || !ctx.game) {
            return QStringLiteral("nobody is casting this; prevent the combat damage by hand");
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<FogEffect>(ctx.game, ctx.caster->getPlayerId(), source));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff == step.addedBuffs.value(0)) {
                return {};
            }
        }
        return QStringLiteral("the combat damage prevention has already ended");
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeFogHandler()
{
    return std::make_shared<FogHandler>();
}
