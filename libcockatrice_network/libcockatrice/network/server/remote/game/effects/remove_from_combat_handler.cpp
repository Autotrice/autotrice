// RemoveFromCombat and ChangeCombatants: the resolve side. The support side is
// libcockatrice/rules/effects/remove_from_combat.cpp.
//
// "Remove target creature from combat" (rule 506.4). The creature stops attacking and blocking:
// combat::removeFromCombat drops its attack and its blocker slots. What it blocked stays blocked (rule 509.1h) unless
// the link says UnblockCreaturesBlockedOnlyBy$ and it was the only blocker. A creature that isn't in combat is left
// alone. Undo puts the whole combat state back from the snapshot taken at resolve time and sets the attacking flag
// again.
//
// ChangeCombatants: the attacker (the ability's own permanent or the link's target) stays attacking but now attacks the
// player or planeswalker its controller picks (a prompt; none is asked when there is nothing else to pick). Blockers
// stay as they are. Undo puts the combat snapshot back. Every other player is an opponent (there are no teams), so
// `Attacking$ Player.OpponentOf CardController` and `Attacking$ True` offer the same candidates.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_combat.h"
#include "../server_game.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("RemoveFromCombat");
const QString kWasAttacking = QStringLiteral("wasAttacking");
const QString kOldDefender = QStringLiteral("oldDefender");
const QString kOldDirect = QStringLiteral("oldDirect");
const QString kNewDefender = QStringLiteral("newDefender");

/// The new defender: a player (cardId -1) or a planeswalker of that player.
struct DefenderRef
{
    int playerId = -1;
    int cardId = -1;
};

QString keyOf(const DefenderRef &d)
{
    return d.cardId < 0 ? QStringLiteral("p%1").arg(d.playerId)
                        : QStringLiteral("c%1:%2").arg(d.playerId).arg(d.cardId);
}

/// Whether @p card is in combat now: an attacker, or a blocker of some attack.
bool inCombat(Server_Game *game, int playerId, const Server_Card *card)
{
    const CombatState &state = game->getCombat();
    if (state.findAttack(playerId, card->getId())) {
        return true;
    }
    for (const CombatAttack &attack : state.getAttacks()) {
        if (attack.blockers.contains({playerId, card->getId()})) {
            return true;
        }
    }
    return false;
}

class ChangeEffect : public PlannedEffect
{
public:
    ChangeEffect(Server_Game *_game, Server_Card *_card, int _playerId, DefenderRef _to)
        : game(_game), card(_card), playerId(_playerId), to(_to)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        CombatState &state = game->getCombat();
        const CombatAttack *found = state.findAttack(playerId, card->getId());
        if (!found) {
            return;
        }
        CombatAttack attack = *found;
        const auto snapshot = std::make_shared<CombatState>(state);
        const int oldPlayer = attack.defenderPlayerId;
        const int oldCard = attack.defenderCardId;
        if (oldPlayer == to.playerId && oldCard == to.cardId) {
            return;
        }
        attack.defenderPlayerId = to.playerId;
        attack.defenderCardId = to.cardId;
        state.setAttack(attack);
        const QPair<quintptr, int> source{quintptr(card), card->getZoneChanges()};
        bool oldDirect = false;
        if (oldPlayer != to.playerId) {
            oldDirect = game->noteAttackedPlayer(source, oldPlayer, false, playerId);
            game->noteAttackedPlayer(source, to.playerId, true, playerId, to.cardId < 0);
        }
        combat::sendChanged(game, ges);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = playerId;
        undoStep.cardId = card->getId();
        undoStep.combatBefore = snapshot;
        undoStep.data.insert(kWasAttacking, false);
        undoStep.data.insert(kOldDefender, oldPlayer);
        undoStep.data.insert(kOldDirect, oldDirect);
        undoStep.data.insert(kNewDefender, to.playerId);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    int playerId;
    DefenderRef to;
};

class RemoveEffect : public PlannedEffect
{
public:
    RemoveEffect(Server_Game *_game, Server_Card *_card, int _playerId, bool _unblock)
        : game(_game), card(_card), playerId(_playerId), unblock(_unblock)
    {
    }

    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        const auto snapshot = std::make_shared<CombatState>(game->getCombat());
        const bool wasAttacking = card->getAttacking();
        if (!combat::removeFromCombat(game, ges, playerId, card->getId(), unblock)) {
            return; // not in combat: nothing happened, nothing to undo
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = playerId;
        undoStep.cardId = card->getId();
        undoStep.combatBefore = snapshot;
        undoStep.data.insert(kWasAttacking, wasAttacking);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    Server_Card *card;
    int playerId;
    bool unblock;
};

class RemoveFromCombatHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("RemoveFromCombat"), QStringLiteral("ChangeCombatants")};
    }

    // t8-518: planChange acts on every entry of EffectPlanContext::targets, and plan already loops over its
    // subjects, so several arrows are read instead of refused.
    bool multipleTargets() const override
    {
        return true;
    }

    QString planChange(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const
    {
        // t8-518: each arrowed attacking creature gets its own question, one after the other. The targets are
        // independent, so a target that can't be reselected (not attacking, no other defender) is skipped, and a
        // declined question only skips that creature.
        QList<EffectTarget> subjects;
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || ctx.targets.isEmpty()) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {};
                }
                return QStringLiteral("this effect needs an attacking creature as its target");
            }
            for (const EffectTarget &each : ctx.targets) {
                if (!each.card || !each.card->getZone() || each.card->getZone()->getName() != ZoneNames::TABLE) {
                    return QStringLiteral("this effect needs a creature on the battlefield as its target");
                }
                subjects.append(each);
            }
        } else if (const QString defined = link.param(QStringLiteral("Defined")).trimmed();
                   !defined.isEmpty() && defined != QLatin1String("Self")) {
            // `Defined$ Valid Creature.attacking`: every matching creature, reselected one after the other.
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the attacking creature is not on the battlefield; change its defender by hand");
            }
            subjects.append({nullptr, card, qobject_cast<Server_Player *>(card->getZone()->getPlayer())});
        }
        for (const EffectTarget &each : subjects) {
            Server_Card *card = each.card;
            Server_Player *controller = each.controller;
            if (!controller && card && card->getZone()) {
                controller = qobject_cast<Server_Player *>(card->getZone()->getPlayer());
            }
            if (!card || !controller) {
                return QStringLiteral("the attacking creature has no controller; change its defender by hand");
            }
            const CombatAttack *attack = ctx.game->getCombat().findAttack(controller->getPlayerId(), card->getId());
            if (!attack) {
                continue; // not attacking: nothing to reselect
            }
            QList<DefenderRef> candidates;
            for (Server_Player *player : ctx.players) {
                if (!player || player == controller) {
                    continue;
                }
                const DefenderRef whole{player->getPlayerId(), -1};
                if (!(attack->defenderPlayerId == whole.playerId && attack->defenderCardId == -1)) {
                    candidates.append(whole);
                }
                Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                if (!ctx.library) {
                    return QStringLiteral("no card scripts; change the defender by hand");
                }
                for (Server_Card *permanent : table->getCards()) {
                    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, permanent, false);
                    if (!facts.typesKnown) {
                        continue;
                    }
                    if (!facts.types.contains(QStringLiteral("Planeswalker"))) {
                        continue;
                    }
                    const DefenderRef ref{player->getPlayerId(), permanent->getId()};
                    if (!(attack->defenderPlayerId == ref.playerId && attack->defenderCardId == ref.cardId)) {
                        candidates.append(ref);
                    }
                }
            }
            if (candidates.isEmpty()) {
                continue; // nothing else to attack: it keeps its defender
            }
            auto labelOf = [&](const DefenderRef &d) {
                Server_Player *player = findLivePlayer(ctx.game, d.playerId);
                if (!player) {
                    return QString();
                }
                if (d.cardId < 0) {
                    return QString::fromStdString(player->getUserInfo()->name());
                }
                Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
                Server_Card *permanent = table ? table->getCard(d.cardId) : nullptr;
                return permanent ? nameOf(permanent) : QString();
            };
            bool anyCard = false;
            bool anyPlayer = false;
            for (const DefenderRef &c : candidates) {
                (c.cardId < 0 ? anyPlayer : anyCard) = true;
            }
            PromptSpec prompt;
            prompt.kind = anyCard && anyPlayer ? PromptSpec::PickMode
                          : anyCard            ? PromptSpec::PickCards
                                               : PromptSpec::PickPlayer;
            prompt.responderId =
                ctx.caster ? ctx.caster->getPlayerId() : controller->getPlayerId(); // the ability's controller picks
            // "you may reselect": an Optional$ link lets the controller keep each defender (none picked); a mandatory
            // one makes them pick. The resolver does not ask a separate yes / no for this link (askedByHandler).
            prompt.min = link.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True") ? 0 : 1;
            prompt.max = 1;
            prompt.text = QStringLiteral("Choose what %1 attacks").arg(nameOf(card));
            for (const DefenderRef &c : candidates) {
                PromptOption o;
                o.key = keyOf(c);
                o.label = labelOf(c);
                o.playerId = c.playerId;
                if (c.cardId >= 0) {
                    o.zoneName = ZoneNames::TABLE;
                    o.cardId = c.cardId;
                }
                prompt.options.append(o);
            }
            QStringList keys;
            if (!ctx.ask || !ctx.ask(prompt, keys)) {
                return {};
            }
            if (keys.isEmpty()) {
                continue; // declined for this creature
            }
            bool chosen = false;
            for (const DefenderRef &c : candidates) {
                if (keyOf(c) == keys.first()) {
                    out.effects.append(std::make_shared<ChangeEffect>(ctx.game, card, controller->getPlayerId(), c));
                    chosen = true;
                    break;
                }
            }
            if (!chosen) {
                return QStringLiteral("the chosen defender is not offered; change it by hand");
            }
        }
        return {};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.api == QLatin1String("ChangeCombatants")) {
            return planChange(link, ctx, out);
        }
        QList<EffectTarget> subjects;
        const QString defined = link.param(QStringLiteral("Defined")).trimmed();
        if (link.has(QStringLiteral("ValidTgts"))) {
            if (!ctx.targeted || !ctx.targetCard) {
                if (link.param(QStringLiteral("TargetMin")).trimmed() == QLatin1String("0")) {
                    return {};
                }
                return QStringLiteral("this effect needs a creature as its target");
            }
            if (ctx.targetZone != ZoneNames::TABLE) {
                return QStringLiteral("this effect needs a creature on the battlefield as its target");
            }
            subjects.append({nullptr, ctx.targetCard, ctx.targetController});
        } else if (!defined.isEmpty() && defined != QLatin1String("Self")) {
            if (const QString reason =
                    definedresolver::resolveCards(rules::DefinedSpec::parse(defined), ctx, ZoneNames::TABLE, subjects);
                !reason.isEmpty()) {
                return reason;
            }
        } else {
            Server_Card *card = ctx.sourcePermanent;
            if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
                return QStringLiteral("the creature to remove from combat is not on the battlefield; do it by hand");
            }
            subjects.append({nullptr, card, qobject_cast<Server_Player *>(card->getZone()->getPlayer())});
        }
        const bool unblock = !link.param(QStringLiteral("UnblockCreaturesBlockedOnlyBy")).trimmed().isEmpty();
        // RememberRemovedFromCombat$ True: the creatures actually in combat are kept for the later links (the
        // Forge script clears them with Cleanup ClearRemembered$ when it is done). Planned here, where the resolve's
        // remembered set lives; a creature not in combat is not remembered, since the removal does nothing to it.
        const bool rememberRemoved =
            link.param(QStringLiteral("RememberRemovedFromCombat")).trimmed() == QLatin1String("True");
        for (const EffectTarget &each : subjects) {
            if (!each.card || !each.controller) {
                return QStringLiteral("the creature to remove from combat is not on the battlefield; do it by hand");
            }
            const int controllerId = each.controller->getPlayerId();
            if (rememberRemoved && ctx.remembered && inCombat(ctx.game, controllerId, each.card)) {
                ctx.remembered->produced = true;
                if (!ctx.remembered->cards.contains(each.card)) {
                    ctx.remembered->cards.append(each.card);
                }
            }
            out.effects.append(std::make_shared<RemoveEffect>(ctx.game, each.card, controllerId, unblock));
        }
        return {};
    }

    QString checkUndo(Server_Game *game, const ResolveUndoStep &step) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        Server_CardZone *table = p ? p->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!table || !table->getCard(step.cardId)) {
            return QStringLiteral("a creature removed from combat is no longer on the battlefield");
        }
        return {};
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        Server_Player *p = findLivePlayer(game, step.playerId);
        const Server_Card *card = p->getZones().value(ZoneNames::TABLE)->getCard(step.cardId);
        if (step.combatBefore) {
            game->getCombat() = *step.combatBefore;
        }
        if (step.data.contains(kNewDefender) &&
            step.data.value(kOldDefender).toInt() != step.data.value(kNewDefender).toInt()) {
            const QPair<quintptr, int> source{quintptr(card), card->getZoneChanges()};
            game->noteAttackedPlayer(source, step.data.value(kNewDefender).toInt(), false, step.playerId);
            game->noteAttackedPlayer(source, step.data.value(kOldDefender).toInt(), true, step.playerId,
                                     step.data.value(kOldDirect).toBool());
        }
        if (step.data.value(kWasAttacking).toBool() && !card->getAttacking()) {
            p->setCardAttrHelper(ges, step.playerId, ZoneNames::TABLE, step.cardId, AttrAttacking, QStringLiteral("1"));
        }
        combat::sendChanged(game, ges);
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeRemoveFromCombatHandler()
{
    return std::make_shared<RemoveFromCombatHandler>();
}
