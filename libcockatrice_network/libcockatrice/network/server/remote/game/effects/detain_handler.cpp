// Detain (CR 701.35): the resolve side. The support side is libcockatrice/rules/effects/detain.cpp.
//
// A detained permanent can't attack or block and its activated abilities (mana abilities too) can't be activated
// until the detainer's next turn. The detain is an EndOfTurnBuff (detainedBy) on each permanent, kept until the
// detainer's next turn begins (Duration::untilTurnOf, ended by Server_Game::sweepDurations) and dropped when
// the permanent leaves the battlefield. The buff lives in the game, so it survives a reconnect with the rest of the
// game state. Combat declarations are advisory (combatRestrictionIssues reports a detained attacker or blocker) and
// activationRefusal refuses an automated activation; play by hand still works. Undo removes the buffs.
#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Detain");

class DetainEffect : public PlannedEffect
{
public:
    DetainEffect(Server_Game *_game, QList<EffectTarget> _subjects, int _detainerId, const QString &_sourceName)
        : game(_game), subjects(std::move(_subjects)), detainerId(_detainerId), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        QList<EndOfTurnBuff> buffs;
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller || !serverrules::exists(each.card)) {
                continue;
            }
            EndOfTurnBuff buff;
            buff.targetPlayerId = each.controller->getPlayerId();
            buff.targetCardId = each.card->getId();
            buff.sourceName = sourceName;
            buff.detainedBy = detainerId;
            buff.duration = serverrules::Duration::untilTurnOf(detainerId);
            buffs.append(buff);
        }
        if (buffs.isEmpty()) {
            return;
        }
        game->addEotBuffs(buffs);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = buffs.first().targetPlayerId;
        undoStep.cardId = buffs.first().targetCardId;
        undoStep.addedBuffs = buffs;
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    QList<EffectTarget> subjects;
    int detainerId;
    QString sourceName;
};

class DetainHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Detain")};
    }

    bool multipleTargets() const override
    {
        return true;
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (!ctx.caster) {
            return QStringLiteral("Detain needs the player who detains; do it by hand");
        }
        QList<EffectTarget> subjects;
        if (!link.has(QStringLiteral("ValidTgts"))) {
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined), ctx,
                    ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            if (!ctx.targeted) {
                return {}; // "up to N" targets and none chosen: nothing is detained
            }
            if (ctx.targets.isEmpty()) {
                if (ctx.targetCard && ctx.targetZone == ZoneNames::TABLE) {
                    EffectTarget one;
                    one.card = ctx.targetCard;
                    one.controller = ctx.targetController;
                    subjects.append(one);
                }
            } else {
                for (const EffectTarget &each : ctx.targets) {
                    if (!each.card) {
                        return QStringLiteral("Detain needs permanents as its targets");
                    }
                    subjects.append(each);
                }
            }
        }
        QList<EffectTarget> live;
        effectsupport::liveSubjects(ctx, subjects, effectsupport::LeavingPolicy::Skip, QString(), live);
        QList<EffectTarget> kept;
        for (const EffectTarget &each : live) {
            if (each.card && each.controller && serverrules::exists(each.card)) {
                kept.append(each);
            }
        }
        if (!kept.isEmpty()) {
            const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
            out.effects.append(std::make_shared<DetainEffect>(ctx.game, kept, ctx.caster->getPlayerId(), source));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        for (const EndOfTurnBuff &added : step.addedBuffs) {
            bool found = false;
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                found = found || buff == added;
            }
            if (!found) {
                return QStringLiteral("the detain has already lapsed or been undone");
            }
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDetainHandler()
{
    return std::make_shared<DetainHandler>();
}
