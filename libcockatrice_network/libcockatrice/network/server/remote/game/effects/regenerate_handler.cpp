// Regenerate: the resolve side. The support side is libcockatrice/rules/effects/regenerate.cpp.
//
// A regeneration shield is an until-end-of-turn buff (EndOfTurnBuff::regenShield) on one permanent, cleared by the
// turn-ended hook with the other buffs. The resolver's lethal-damage and Destroy paths use one up (see
// regenerateCard() in server_card_effects.cpp): the permanent is tapped and healed instead of destroyed, unless the
// destruction says it can't be regenerated. This handler grants the shield and undoes both that grant and a use.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_mutators.h"
#include "../server_player.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("Regenerate");
const QString kMode = QStringLiteral("mode");
const QString kGrant = QStringLiteral("grant");

/// Puts a regeneration shield on one permanent until end of turn.
class GrantShieldEffect : public PlannedEffect
{
public:
    GrantShieldEffect(Server_Game *_game,
                      Server_Card *_card,
                      Server_AbstractPlayer *_controller,
                      const QString &_sourceName)
        : game(_game), card(_card), controller(_controller), sourceName(_sourceName)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        EndOfTurnBuff shield;
        shield.targetPlayerId = controller->getPlayerId();
        shield.targetCardId = card->getId();
        shield.sourceName = sourceName;
        shield.regenShield = true;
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
    QString sourceName;
};

class RegenerateHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("Regenerate")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        // RegenerationAbility$ (a sub-ability that runs when the shield is used) and the RememberObjects$ that feeds it
        // need a hook in the resolver's regenerateCard(); the support check refuses them, and so does this.
        for (const QString &param : {QStringLiteral("RegenerationAbility"), QStringLiteral("RememberObjects")}) {
            if (link.has(param)) {
                const QString reason =
                    QStringLiteral("Regenerate %1 is not resolved by the server yet; do it by hand").arg(param);
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
        }
        QList<EffectTarget> subjects;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard || ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a permanent as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (link.has(QStringLiteral("Defined")) &&
                   link.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Self")) {
            // COMBAT-REQS: Enchanted, Equipped, ParentTarget, Remembered, `Valid <selector>`: one shield each.
            if (const QString reason = definedresolver::resolveCards(
                    rules::DefinedSpec::parse(link.param(QStringLiteral("Defined")).trimmed()), ctx, ZoneNames::TABLE,
                    subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the permanent to regenerate is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, card, qobject_cast<Server_Player *>(card->getZone()->getPlayer())});
        }
        const QString source = ctx.spell && !ctx.spell->getFaceDown() ? ctx.spell->getName() : QString();
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller) {
                return QStringLiteral("the permanent to regenerate is not on the battlefield; do it by hand");
            }
            if (ctx.isLeaving && ctx.isLeaving(each.card)) {
                return QStringLiteral("%1 is leaving the battlefield; regenerate it by hand").arg(nameOf(each.card));
            }
            out.effects.append(std::make_shared<GrantShieldEffect>(ctx.game, each.card, each.controller, source));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            // The shield is gone once it was used (or the turn ended, or its permanent left).
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff == step.addedBuffs.value(0)) {
                    return {};
                }
            }
            return QStringLiteral("the regeneration shield has already been used or has expired");
        }
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
            return QStringLiteral("a regenerated permanent is no longer on the battlefield");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        if (step.data.value(kMode).toString() == kGrant) {
            game->removeEotBuffs(step.addedBuffs);
            return;
        }
        // A use of the shield: untap and re-mark the damage as it was, and give the shield back.
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
        const Server_Card *permanent = table->getCard(step.cardId);
        if (!step.tappedBefore && permanent->getTapped()) {
            mutators::setCardTapped(p, ges, step.cardId, false, false);
        }
        if (step.delta > 0) {
            mutators::setCardDamage(p, ges, step.cardId, permanent->getDamage() + step.delta);
        }
        if (step.combatBefore) {
            game->getCombat() = *step.combatBefore;
            if (step.data.value(QStringLiteral("wasAttacking")).toBool() && !permanent->getAttacking()) {
                p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAttacking,
                                     QStringLiteral("1"));
            }
            combat::sendChanged(game, ges);
        }
        game->addEotBuffs(step.addedBuffs);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeRegenerateHandler()
{
    return std::make_shared<RegenerateHandler>();
}
