// DelayedTrigger: the resolve side. The support side is DelayedTriggerSpec in
// libcockatrice/rules/effects/effect_static.cpp. Resolving the link registers a one-shot trigger owned by the link's
// controller as an EffectStatic entry marked `delayed` (server_effect_statics.h). The existing trigger offer path
// offers it when the named phase begins (the trigger line is the link's own SVar, read as a `Mode$ Phase` trigger;
// DELAYED-TRIGGER: or as a `Mode$ ChangesZone` trigger that only a carried card leaving the battlefield sets off), the
// entry then stops offering, and it is removed once that offer has left the stack, at the end of the turn for
// `ThisTurn$`, or when its controller leaves. The cards `RememberObjects$` names travel on the entry and seed the
// offer's Execute chain as `Remembered`. Generic over every card: nothing here looks at a card name.

#include "../defined_resolver.h"
#include "../effect_handler.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("DelayedTrigger");

class DelayedTriggerEffect : public PlannedEffect
{
public:
    DelayedTriggerEffect(Server_Game *_game,
                         const EffectStatic &_entry,
                         const QList<Server_Card *> &_cards,
                         bool _dropMoved)
        : game(_game), entry(_entry), cards(_cards), dropMoved(_dropMoved)
    {
    }

    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        for (const Server_Card *card : cards) {
            const Server_CardZone *zone = card->getZone();
            if (zone) {
                entry.remembered.append({card, card->getId(), zone->getName(), card->getZoneChanges()});
                // DELAYED-REFS: off the battlefield a card that moves is another object (rule 400.7), so it is
                // dropped from the set. On it the zone-change count decides when the trigger resolves instead, because
                // a change of controller gives the card a new id without making it a new object.
                if (dropMoved && zone->getName() != QLatin1String(ZoneNames::TABLE)) {
                    entry.forgetOnMoved = true;
                }
            }
        }
        entry.id = game->addEffectStatic(entry);
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = entry.controllerId;
        undoStep.data.insert(QStringLiteral("effectId"), entry.id);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    EffectStatic entry;
    QList<Server_Card *> cards;
    bool dropMoved; ///< a remembered card that leaves its (non-battlefield) zone is forgotten
};

/// DELAYED-REFS: the card @p which names in the event recorded on @p offer; null when it has moved since. False when
/// the event supplied no such card at all.
bool eventCard(const Server_Card &offer, rules::DelayedTriggerSpec::TriggeredObject which, Server_Card *&card)
{
    using Object = rules::DelayedTriggerSpec::TriggeredObject;
    const TriggerEventRecord &event = offer.getOfferedEvent();
    switch (which) {
        case Object::NewCard:
            card = event.newCardPtr();
            return event.newCardZoneChanges >= 0;
        case Object::Card:
            // F3-8: `TriggeredCardLKICopy`, the card that set the outer trigger off. Still the same object: the
            // event's own card. Already moved once (a dies or sacrifice trigger): the object it became, which is
            // what a copy of its last known information names.
            card = event.cardPtr();
            if (!card) {
                card = event.newCardPtr();
            }
            return event.cardZoneChanges >= 0 || event.newCardZoneChanges >= 0;
        case Object::Attacker:
            card = event.attackerPtr();
            return event.attackerZoneChanges >= 0;
        case Object::Blocker:
            card = event.blockerPtr();
            return event.blockerZoneChanges >= 0;
        case Object::Target:
            card = event.damagedCardPtr();
            return event.damagedCardZoneChanges >= 0;
        case Object::None:
            break;
    }
    return false;
}

class DelayedTriggerHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return kFamily;
    }

    QStringList apis() const override
    {
        return {QStringLiteral("DelayedTrigger")};
    }

    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        const rules::CardFace *spellFace = ctx.spell ? serverrules::printedFaceOf(*ctx.library, ctx.spell) : nullptr;
        const QMap<QString, QString> *svars = ctx.svars ? ctx.svars : spellFace ? &spellFace->svars : nullptr;
        if (!svars) {
            return QStringLiteral("this delayed trigger's script is not known; do it by hand");
        }
        const rules::DelayedTriggerSpec spec = rules::DelayedTriggerSpec::parse(link, *svars);
        if (!spec.supported()) {
            return QStringLiteral("this delayed trigger is done by hand");
        }
        Server_Card *source = ctx.spell && !ctx.spell->isOfferedTrigger() ? ctx.spell : ctx.sourcePermanent;
        if (!source && ctx.spell) {
            // DELAYED-REFS: a "when this dies" offer names no source permanent: its source is the event's own card.
            auto *left = qobject_cast<Server_Card *>(ctx.spell->getOfferedEvent().newCard.data());
            source = left && left->getName() == ctx.spell->getName() ? left : nullptr;
        }
        if (!source || !source->getZone() || !source->getZone()->getPlayer() || !ctx.caster) {
            return QStringLiteral("the source of this delayed trigger has left; do it by hand");
        }
        const rules::CardFace *sourceFace = serverrules::printedFaceOf(*ctx.library, source);
        if (!sourceFace || sourceFace->svars.value(spec.svar) != svars->value(spec.svar)) {
            return QStringLiteral("the face this delayed trigger comes from is not known; do it by hand");
        }

        const bool fromEvent = spec.triggeredObject != rules::DelayedTriggerSpec::TriggeredObject::None;
        if (fromEvent && (!ctx.spell || !ctx.spell->isOfferedTrigger())) {
            return QStringLiteral("this delayed trigger needs the event of an offered trigger; do it by hand");
        }
        QList<Server_Card *> cards;
        QList<int> rememberedPlayerIds;
        const QString filter =
            spec.rememberObjects.startsWith(QLatin1String("Targeted.")) ? spec.rememberObjects.mid(9) : QString();
        if (spec.rememberObjects == QLatin1String("Targeted") ||
            spec.rememberObjects == QLatin1String("ParentTarget") || !filter.isEmpty()) {
            QList<EffectTarget> named = ctx.targets;
            if (named.isEmpty() && (ctx.targetCard || ctx.targetPlayer)) {
                named.append({ctx.targetPlayer, ctx.targetCard, ctx.targetController});
            }
            if (named.isEmpty()) {
                if (!spec.onlyIfRemembered) {
                    return QStringLiteral(
                        "this delayed trigger needs the target of an earlier link, and there is none; do it by hand");
                }
            }
            for (const EffectTarget &target : named) {
                if (!target.card) {
                    return QStringLiteral("this delayed trigger remembers a player; do it by hand");
                }
                if (!filter.isEmpty()) {
                    const QString selector =
                        filter.startsWith(QLatin1String("You")) ? QStringLiteral("Card.") + filter : filter;
                    const rules::Match match = rules::ValidSelector::parse(selector).matches(
                        serverrules::factsOf(*ctx.library, target.card, target.controller == ctx.caster));
                    if (match == rules::Match::Unknown) {
                        return QStringLiteral("can't tell whether this delayed trigger remembers its target; "
                                              "do it by hand");
                    }
                    if (match != rules::Match::Yes) {
                        continue;
                    }
                }
                cards.append(target.card);
            }
        } else if (spec.rememberObjects == QLatin1String("Self")) {
            Server_Card *self = ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell;
            if (self) {
                cards.append(self);
            }
        } else if (fromEvent) {
            Server_Card *card = nullptr;
            if (!eventCard(*ctx.spell, spec.triggeredObject, card)) {
                return QStringLiteral("the event that set this trigger off names no such card; do it by hand");
            }
            // Moved since the event: another object (rule 400.7). The trigger is still made, with nothing to act on.
            if (card) {
                cards.append(card);
            }
        } else if (spec.rememberObjects == QLatin1String("ImprintedLKI")) {
            // F3-8: the cards imprinted on the link's source (by `Imprint$ True`, `ImprintTokens$` or
            // `ImprintCards$`), carried so the trigger can return or sacrifice them later. An imprint made by an
            // earlier link of this same resolve is not on the permanent yet: the resolve tracks it as it plans.
            Server_Card *imprintSource = ctx.sourcePermanent ? ctx.sourcePermanent : source;
            cards = imprintSource->getImprintedCards();
            if (ctx.remembered) {
                for (Server_Card *card : ctx.remembered->imprinted) {
                    if (!cards.contains(card)) {
                        cards.append(card);
                    }
                }
            }
        } else if (spec.rememberObjects == QLatin1String("RememberedController")) {
            // The controller of the cards an earlier link of this resolve remembered, carried as a player (its Draw
            // reads it as `Remembered`). Read now: the card may have left before the trigger fires.
            QList<Server_Player *> named;
            if (const QString reason =
                    definedresolver::resolvePlayers(rules::PlayerSpec::parse(spec.rememberObjects), ctx, named);
                !reason.isEmpty()) {
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            for (Server_Player *p : named) {
                rememberedPlayerIds.append(p->getPlayerId());
            }
        } else if (!spec.rememberObjects.isEmpty()) { // Remembered, RememberedLKI
            if (!ctx.remembered || !ctx.remembered->produced) {
                return QStringLiteral(
                    "this delayed trigger uses cards remembered by another effect, which the server doesn't keep; "
                    "do it by hand");
            }
            cards = ctx.remembered->cards;
        }
        // The condition reads the cards the chain remembered when the trigger carries none of its own: "if a land was
        // put onto the battlefield this way". Without them the trigger is not registered.
        QList<Server_Card *> judged = cards;
        if (spec.conditionOnChain) {
            if (!ctx.remembered || !ctx.remembered->produced) {
                const QString reason =
                    QStringLiteral("this delayed trigger's condition reads cards remembered by another effect, which "
                                   "the server doesn't keep; do it by hand");
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            judged = ctx.remembered->cards;
        }
        if (!spec.conditionSelector.isEmpty()) {
            const rules::ValidSelector condition = rules::ValidSelector::parse(spec.conditionSelector);
            bool anyMatch = false;
            for (Server_Card *card : judged) {
                const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
                const rules::Match match = condition.matches(serverrules::factsOf(*ctx.library, card, mine));
                if (match == rules::Match::Unknown) {
                    const QString reason =
                        QStringLiteral("can't tell whether this delayed trigger's condition holds; do it by hand");
                    gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                      reason, QStringLiteral("resolve"));
                    return reason;
                }
                anyMatch = anyMatch || match == rules::Match::Yes;
            }
            if (!anyMatch) {
                judged.clear();
                cards.clear(); // the condition fails: nothing is registered
            }
        }
        if (spec.onlyIfRemembered && (spec.conditionOnChain ? judged.isEmpty() : cards.isEmpty())) {
            return {}; // "if the card is still there": nothing to carry, nothing is registered
        }

        // DELAYED-DEFINED-PLAYER: `DelayedTriggerDefinedPlayer$ Targeted` waits for the targeted player's phase. The
        // player is carried on the entry like a remembered one so the Phase filter can judge it.
        if (spec.definedPlayer == QLatin1String("Targeted")) {
            Server_Player *defined = ctx.targetPlayer;
            if (!defined) {
                for (const EffectTarget &target : ctx.targets) {
                    if (!defined && target.player) {
                        defined = target.player;
                    }
                }
            }
            if (!defined) {
                const QString reason = QStringLiteral(
                    "this delayed trigger waits for a targeted player, and there is none; do it by hand");
                gaplog::recordGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                  QStringLiteral("resolve"));
                return reason;
            }
            rememberedPlayerIds.append(defined->getPlayerId());
        }

        EffectStatic entry;
        entry.controllerId = ctx.caster->getPlayerId();
        entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.triggers = {spec.svar};
        entry.delayed = true;
        entry.duration = spec.thisTurn ? serverrules::Duration() : serverrules::Duration::permanent();
        entry.armed = !spec.nextTurn;
        // A player carried by `RememberObjects$ RememberedController` (or a defined targeted player) is kept apart
        // from the remembered cards: a link may carry both.
        entry.remembers = !cards.isEmpty() || (!spec.rememberObjects.isEmpty() && rememberedPlayerIds.isEmpty());
        if (!rememberedPlayerIds.isEmpty()) {
            entry.remembersPlayer = true;
            entry.rememberedPlayers = rememberedPlayerIds;
        }
        if (spec.rememberNumber) {
            // RememberNumber$ True: carry the number an earlier link of this resolve remembered (a countered spell's
            // mana value). Without one the trigger could only guess its amount, so it stays manual.
            if (!ctx.remembered || !ctx.remembered->amount) {
                return QStringLiteral("this delayed trigger needs a remembered number that is not known; do it by "
                                      "hand");
            }
            entry.rememberedNumber = ctx.remembered->amount;
        }
        out.effects.append(std::make_shared<DelayedTriggerEffect>(ctx.game, entry, cards, fromEvent));
        return {};
    }

    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {}; // a trigger that already fired or lapsed leaves nothing to take back
    }

    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &) const override
    {
        game->removeEffectStaticById(step.data.value(QStringLiteral("effectId")).toInt());
    }
};

} // namespace

std::shared_ptr<const EffectHandler> effecthandlers::makeDelayedTriggerHandler()
{
    return std::make_shared<DelayedTriggerHandler>();
}
