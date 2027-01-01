// AttackEnlist: the resolve side. The support side is libcockatrice/rules/effects/attack_enlist.cpp. The link is the
// one an OptionalAttackCost offer with `Cost$ Enlist` resolves (rules::OptionalAttackCost::resolveLink): tap a
// nonattacking creature you control without summoning sickness, then the attacker gets +X/+0 until end of turn, X being
// the tapped creature's power (CR 702.154). The tap is the Tap handler's own planned effect and the +X/+0 is one
// end-of-turn buff, so their undo steps (untap, remove the buff) make the whole enlist one undoable unit.

#include "../effect_handler.h"
#include "../effect_support_utils.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_builder.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("AttackEnlist");

} // namespace

namespace effecthandlers
{
QList<Server_Card *>
enlistCandidates(const rules::CardScriptLibrary &library, Server_Player *controller, const Server_Card *attacker)
{
    QList<Server_Card *> candidates;
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table) {
        return candidates;
    }
    for (Server_Card *card : table->getCards()) {
        // CR 702.154a: another untapped creature you control that isn't attacking and doesn't have summoning sickness.
        // The attacker itself is attacking, so it is never one of them.
        if (card == attacker || card->getTapped() || card->getAttacking() || card->getFaceDown() ||
            !serverrules::exists(card)) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        if (facts.typesKnown && !facts.types.contains(QStringLiteral("Creature"))) {
            continue;
        }
        if (card->getSummoningSick() && !facts.keywords.contains(QStringLiteral("Haste"))) {
            continue;
        }
        candidates.append(card);
    }
    return candidates;
}
} // namespace effecthandlers

namespace
{

/// The +X/+0 the attacker keeps until end of turn, as a Pump would give it: one end-of-turn buff, removed by the
/// framework's EotBuff undo step.
class EnlistPowerEffect : public PlannedEffect
{
public:
    EnlistPowerEffect(Server_Card *_attacker, Server_Player *_controller, int _power)
        : attacker(_attacker), controller(_controller), power(_power)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        if (power == 0) {
            return;
        }
        EndOfTurnBuff buff;
        buff.targetPlayerId = controller->getPlayerId();
        buff.targetCardId = attacker->getId();
        buff.targetCard = attacker;
        buff.targetZoneChanges = attacker->getZoneChanges();
        buff.sourceName = attacker->getName();
        buff.addPower = power; // the duration default is until end of turn
        controller->getGame()->addEotBuffs({buff});
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::EotBuff;
        step.playerId = controller->getPlayerId();
        step.cardId = attacker->getId();
        step.addedBuffs = {buff};
        undoSteps.append(step);
    }

private:
    Server_Card *attacker;
    Server_Player *controller;
    int power;
};

class AttackEnlistHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("AttackEnlist")};
    }

    QString plan(const rules::ScriptAbility &, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        Server_Card *attacker = ctx.sourcePermanent;
        Server_CardZone *attackerZone = attacker ? attacker->getZone() : nullptr;
        Server_CardZone *table = ctx.caster ? ctx.caster->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!attacker || !attackerZone || attackerZone->getName() != QLatin1String(ZoneNames::TABLE) ||
            attackerZone->getPlayer() != ctx.caster || !table || !ctx.library) {
            return QStringLiteral("only an attacking creature on your battlefield can enlist");
        }
        if (attacker->getFaceDown()) {
            return QStringLiteral("a face-down creature enlists by hand");
        }
        QList<Server_Card *> candidates;
        QMap<int, int> powerOf;
        for (Server_Card *card :
             effectsupport::liveCards(ctx, effecthandlers::enlistCandidates(*ctx.library, ctx.caster, attacker))) {
            const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true, false);
            if (!facts.powerKnown) {
                return QStringLiteral("can't tell %1's power; enlist by hand").arg(nameOf(card));
            }
            candidates.append(card);
            powerOf.insert(card->getId(), facts.power);
        }
        if (candidates.isEmpty()) {
            return {}; // nothing to tap: the offer does nothing
        }
        if (candidates.size() > 100) {
            return QStringLiteral("too many creatures to list; enlist by hand");
        }
        Server_Card *chosen = candidates.first();
        if (candidates.size() > 1) {
            PromptSpec prompt;
            prompt.kind = PromptSpec::PickCards;
            prompt.responderId = ctx.caster->getPlayerId();
            prompt.min = 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Enlist: tap a nonattacking creature you control");
            for (Server_Card *card : candidates) {
                PromptOption o;
                o.key = QStringLiteral("c%1").arg(card->getId());
                o.label = QStringLiteral("%1 (power %2)").arg(nameOf(card)).arg(powerOf.value(card->getId()));
                o.playerId = ctx.caster->getPlayerId();
                o.zoneName = ZoneNames::TABLE;
                o.cardId = card->getId();
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask(prompt, keys)) {
                return {}; // the resolver reports the question, or why the stored answer no longer fits
            }
            chosen = nullptr;
            for (Server_Card *card : candidates) {
                if (!chosen && keys.contains(QStringLiteral("c%1").arg(card->getId()))) {
                    chosen = card;
                }
            }
            if (!chosen) {
                return QStringLiteral("no creature was chosen to enlist");
            }
        }
        // Tap it as the cost: the Tap handler's own effect (with its undo step).
        const EffectHandler *tap = EffectHandlerRegistry::instance().find(QStringLiteral("Tap"));
        if (!tap) {
            return QStringLiteral("Tap is not available; enlist by hand");
        }
        EffectPlanContext tapContext = ctx;
        tapContext.sourcePermanent = chosen;
        if (const QString reason =
                tap->plan(rules::LinkBuilder::db("Tap").param("Defined", "Self").build(), tapContext, out);
            !reason.isEmpty()) {
            return reason;
        }
        out.effects.append(std::make_shared<EnlistPowerEffect>(attacker, ctx.caster, powerOf.value(chosen->getId())));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // the steps are the Tap family's own and the framework's EotBuff ones
    }

    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeAttackEnlistHandler()
{
    return std::make_shared<AttackEnlistHandler>();
}
