// PreventDamage: the resolve side. The support side is libcockatrice/rules/effects/prevent_damage.cpp.
//
// A prevention shield is an until-end-of-turn buff (EndOfTurnBuff::preventAmount) on one permanent, cleared by the
// turn-ended hook with the other buffs. The resolver's damage steps and the combat damage deal use it up
// (effectsupport::usePreventShields): the next that much damage dealt to the permanent is not dealt. This handler grants
// the shield and undoes both that grant and a use. A shield on a player is keyed with card id -1 (the resolver's player damage steps and combat
// damage to a player use it too); manual damage never passes through a shield.

#include "../effect_handler.h"
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("PreventDamage");
const QString kMode = QStringLiteral("mode");
const QString kGrant = QStringLiteral("grant");

/// Puts a prevention shield on one permanent until end of turn.
class GrantPreventionEffect : public PlannedEffect
{
public:
    GrantPreventionEffect(Server_Game *_game, Server_Card *_card, Server_AbstractPlayer *_controller, int _amount,
                          const QString &_sourceName)
        : game(_game), card(_card), controller(_controller), amount(_amount), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = controller->getPlayerId();
        shield.targetCardId = card ? card->getId() : -1;
        shield.sourceName = sourceName;
        shield.preventAmount = amount;
        game->addEotBuffs({shield});
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = shield.targetPlayerId;
        undoStep.cardId = shield.targetCardId;
        undoStep.addedBuffs = {shield};
        undoStep.data.insert(kMode, kGrant);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    Server_AbstractPlayer *controller;
    int amount;
    QString sourceName;
};

class PreventDamageHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("PreventDamage")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Card *card = nullptr;
        Server_AbstractPlayer *controller = nullptr;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (ctx.targeted && !ctx.targetCard && ctx.targetPlayer) {
                // A player target: the shield is keyed to the player with card id -1.
                card = nullptr;
                controller = ctx.targetPlayer;
            } else if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target; prevent the damage by hand");
            }
            else {
                card = ctx.targetCard;
                controller = ctx.targetController;
            }
        } else if (link.param(QStringLiteral("Defined")).trimmed() == QLatin1String("You")) {
            // Defined$ You: a shield on the caster, keyed to the player with card id -1.
            card = nullptr;
            controller = ctx.caster;
        } else {
            const QString defined = link.param(QStringLiteral("Defined")).trimmed();
            card = defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped")
                       ? (ctx.sourcePermanent ? ctx.sourcePermanent->getParentCard() : nullptr)
                       : ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to protect is not on the battlefield; prevent the damage by hand");
            }
            controller = card->getZone()->getPlayer();
        }
        if (!controller || (card && ctx.isLeaving && ctx.isLeaving(card))) {
            return QStringLiteral("%1 is leaving the battlefield; prevent the damage by hand").arg(card ? nameOf(card) : QString());
        }
        const QString text = link.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
        int amount = EndOfTurnBuff::kPreventAll;
        if (text != QLatin1String("All")) {
            bool literal = false;
            text.toInt(&literal);
            // The count is worked out here, once; the shield keeps that number. A literal below 1 is refused, a
            // computed 0 (or less) just makes no shield.
            if (!effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &amount, QStringLiteral("1")) ||
                (literal && amount < 1)) {
                return QStringLiteral("the amount to prevent can't be worked out; prevent the damage by hand");
            }
            if (amount < 1) {
                return {};
            }
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        out.effects.append(std::make_shared<GrantPreventionEffect>(ctx.game, card, controller, qMin(amount, EndOfTurnBuff::kPreventAll), source));
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            // The shield is gone once it was used up (or the turn ended, or its permanent left).
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff == step.addedBuffs.value(0)) {
                    return {};
                }
            }
            return QStringLiteral("the damage prevention shield has already been used or has expired");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        if (step.addedBuffs.isEmpty()) {
            return;
        }
        if (step.data.value(kMode).toString() == kGrant) {
            game->removeEotBuffs(step.addedBuffs);
            return;
        }
        // A use of the shield: what it had left (delta) is replaced by the shield as it was.
        if (step.delta > 0) {
            EndOfTurnBuff rest = step.addedBuffs.first();
            rest.preventAmount = step.delta;
            game->removeEotBuffs({rest});
        }
        game->addEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makePreventDamageHandler()
{
    return std::make_shared<PreventDamageHandler>();
}
