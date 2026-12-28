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
#include "../effect_support.h"
#include "../server_card.h"
#include "../server_cardzone.h"
#include "../server_effect_statics.h"
#include "../server_game.h"
#include "../server_gap_recorder.h"
#include "../server_player.h"
#include "../server_rules_support.h"

#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

using effecthandlers::nameOf;

namespace
{

const QString kFamily = QStringLiteral("DelayedTrigger");

/// The server zone name of a Forge `ConditionZone$` word (the zone a delayed trigger's condition checks).
QString serverZoneName(const QString &forgeZone)
{
    static const QMap<QString, QString> zones = {{"Battlefield", ZoneNames::TABLE}, {"Graveyard", ZoneNames::GRAVE},
                                                 {"Exile", ZoneNames::EXILE},       {"Hand", ZoneNames::HAND},
                                                 {"Stack", ZoneNames::STACK},       {"Library", ZoneNames::DECK},
                                                 {"Command", ZoneNames::COMMAND}};
    return zones.value(forgeZone);
}

class DelayedTriggerEffect : public PlannedEffect
{
public:
    DelayedTriggerEffect(Server_Game *_game,
                         const EffectStatic &_entry,
                         const QList<Server_Card *> &_cards,
                         bool _dropMoved,
                         bool _stackable)
        : game(_game), entry(_entry), cards(_cards), dropMoved(_dropMoved), stackable(_stackable)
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
        bool deduped = false;
        if (!stackable) {
            // `Stackable$ False`: the same delayed trigger from a card of the same name, held by the same controller,
            // is already active, so resolving the link again makes no second one.
            const Server_Card *self = serverrules::findCardInAnyZone(game, entry.sourcePlayerId, entry.sourceCardId);
            for (const EffectStatic &existing : game->getEffectStatics()) {
                const Server_Card *other = serverrules::effectSourceCard(game, existing);
                EffectStatic probe = existing;
                probe.id = entry.id;
                probe.sourcePlayerId = entry.sourcePlayerId;
                probe.sourceCardId = entry.sourceCardId;
                if (self && other && other->getName() == self->getName() && probe == entry) {
                    deduped = true;
                    break;
                }
            }
        }
        if (!deduped) {
            entry.id = game->addEffectStatic(entry);
        }
        ResolveUndoStep undoStep;
        undoStep.kind = ResolveUndoStep::Handler;
        undoStep.handler = kFamily;
        undoStep.playerId = entry.controllerId;
        undoStep.data.insert(QStringLiteral("effectId"), deduped ? -1 : entry.id);
        undoSteps.append(undoStep);
    }

private:
    Server_Game *game;
    EffectStatic entry;
    QList<Server_Card *> cards;
    bool dropMoved; ///< a remembered card that leaves its (non-battlefield) zone is forgotten
    bool stackable; ///< `Stackable$ False`: a second identical delayed trigger from the same source is not made
};

/// DELAYED-REFS: the card @p which names in @p event; null when it has moved since. False when the event supplied no
/// such card at all.
bool eventCard(const TriggerEventRecord &event, rules::DelayedTriggerSpec::TriggeredObject which, Server_Card *&card)
{
    using Object = rules::DelayedTriggerSpec::TriggeredObject;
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

        // DELAYED-PARTS: every `&` part of RememberObjects$ is gathered into the one remembered set the trigger
        // carries. A player part is kept apart (the chain reads it as `Remembered` for a player effect).
        QList<Server_Card *> cards;
        QList<int> rememberedPlayerIds;
        bool fromEvent = false;
        const auto addCard = [&cards](Server_Card *card) {
            if (card && !cards.contains(card)) {
                cards.append(card);
            }
        };
        const auto addPlayer = [&rememberedPlayerIds](Server_Player *player) {
            if (player && !rememberedPlayerIds.contains(player->getPlayerId())) {
                rememberedPlayerIds.append(player->getPlayerId());
            }
        };
        const auto refuse = [&](const QString &why) {
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                   QStringLiteral("param:DelayedTrigger.RememberObjects"), QStringLiteral("resolve"));
            return why;
        };
        for (const rules::DelayedTriggerSpec::RememberPart &part : spec.rememberParts) {
            const QString &form = part.form;
            if (part.player) {
                // ChosenPlayer, TargetedOwner, TriggeredCardOwner, RememberedController...: read now, the object
                // may have left before the trigger fires.
                QList<Server_Player *> named;
                if (const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, named);
                    !reason.isEmpty()) {
                    return refuse(reason);
                }
                for (Server_Player *player : named) {
                    addPlayer(player);
                }
            } else if (part.event != rules::DelayedTriggerSpec::TriggeredObject::None) {
                fromEvent = true;
                if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
                    return QStringLiteral("this delayed trigger needs the event of an offered trigger; do it by hand");
                }
                // SPAWNER-REF: a `Spawner>` part names a card of the trigger that spawned this one, whose record the
                // offer carries beside its own.
                if (part.spawner && !ctx.spell->hasSpawnerEvent()) {
                    return QStringLiteral("the trigger that spawned this delayed trigger is no longer known; do it by "
                                          "hand");
                }
                const TriggerEventRecord &record =
                    part.spawner ? ctx.spell->getSpawnerEvent() : ctx.spell->getOfferedEvent();
                Server_Card *card = nullptr;
                if (!eventCard(record, part.event, card)) {
                    return QStringLiteral("the event that set this trigger off names no such card; do it by hand");
                }
                // Moved since the event: another object (rule 400.7). The trigger is still made, with nothing to act
                // on.
                addCard(card);
            } else if (form == QLatin1String("Targeted") || form == QLatin1String("ParentTarget") ||
                       form.startsWith(QLatin1String("Targeted.")) || form.startsWith(QLatin1String("ParentTarget."))) {
                const int dot = form.indexOf(QLatin1Char('.'));
                const QString filter = dot < 0 ? QString() : form.mid(dot + 1).trimmed();
                QList<EffectTarget> named = effectsupport::linkTargets(ctx);
                if (named.isEmpty()) {
                    if (!spec.onlyIfRemembered) {
                        return QStringLiteral("this delayed trigger needs the target of an earlier link, and there is "
                                              "none; do it by hand");
                    }
                }
                for (const EffectTarget &target : named) {
                    if (!target.card) {
                        addPlayer(target.player); // a targeted player (e.g. "that player's next upkeep")
                        continue;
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
                    addCard(target.card);
                }
            } else if (form == QLatin1String("Self")) {
                addCard(ctx.sourcePermanent ? ctx.sourcePermanent : ctx.spell);
            } else if (form.startsWith(QLatin1String("Valid "))) {
                // The battlefield permanents matching the selector when the link resolves (Maddening Imp).
                const rules::ValidSelector selector = rules::ValidSelector::parse(form.mid(6).trimmed());
                if (!ctx.library) {
                    return refuse(QStringLiteral("the server can't judge which permanents this delayed trigger "
                                                 "remembers; do it by hand"));
                }
                for (Server_Player *player : ctx.players) {
                    for (Server_Card *permanent : serverrules::permanentsOf(player)) {
                        if (ctx.isLeaving && ctx.isLeaving(permanent)) {
                            continue;
                        }
                        // A face-down permanent is judged as what it shows: factsOf gives it the 2/2 creature it is,
                        // with no name and no types beyond that, so it can match `Creature` without leaking its face.
                        rules::CardFacts facts = serverrules::factsOf(*ctx.library, permanent, player == ctx.caster);
                        facts.activePlayerKnown = true;
                        facts.controlledByActivePlayer = player->getPlayerId() == ctx.game->getActivePlayer();
                        const rules::Match match = selector.matches(facts);
                        if (match == rules::Match::Unknown) {
                            return refuse(
                                QStringLiteral("can't tell whether %1 matches; do it by hand").arg(nameOf(permanent)));
                        }
                        if (match == rules::Match::Yes) {
                            addCard(permanent);
                        }
                    }
                }
            } else if (form == QLatin1String("Imprinted") || form == QLatin1String("ImprintedLKI")) {
                // F3-8: the cards imprinted on the link's source (by `Imprint$ True`, `ImprintTokens$` or
                // `ImprintCards$`), carried so the trigger can return or sacrifice them later. A same-resolve imprint
                // (including tokens its ImprintTokens$ link made) is read from the resolve's own set; a later resolve
                // gets the source permanent's full set.
                if (const auto cards = definedresolver::imprintedSet(ctx, source)) {
                    for (Server_Card *card : *cards) {
                        addCard(card);
                    }
                }
            } else if (form == QLatin1String("ChosenCard")) {
                if (ctx.remembered && ctx.remembered->chosenProduced) {
                    for (Server_Card *card : ctx.remembered->chosen) {
                        addCard(card);
                    }
                } else if (ctx.sourcePermanent) {
                    for (Server_Card *card : ctx.sourcePermanent->getChosenCards()) {
                        addCard(card);
                    }
                }
            } else if (form == QLatin1String("SacrificedCards")) {
                // The cards a cost or an earlier RememberSacrificed$ link of this resolve sacrificed, as the shared
                // reader names them (same object only, rule 400.7).
                QList<EffectTarget> named;
                if (const QString reason = definedresolver::resolveCardsAnywhere(
                        rules::DefinedSpec::parse(QStringLiteral("Sacrificed")), ctx, named);
                    !reason.isEmpty()) {
                    return refuse(reason);
                }
                for (const EffectTarget &each : named) {
                    addCard(each.card);
                }
            } else if (form == QLatin1String("Remembered") || form == QLatin1String("RememberedLKI") ||
                       form == QLatin1String("RememberedCard")) {
                if (!ctx.remembered || !ctx.remembered->produced) {
                    return QStringLiteral("this delayed trigger uses cards remembered by another effect, which the "
                                          "server doesn't keep; do it by hand");
                }
                for (Server_Card *card : ctx.remembered->cards) {
                    addCard(card);
                }
            } else {
                return refuse(QStringLiteral("this RememberObjects$ form is not read; do it by hand"));
            }
        }
        // DELAYED-CHAIN-REMEMBERED: with no RememberObjects$ of its own, the delayed trigger still carries what the
        // setting-up resolve remembered when its Execute$ chain reads it as `Remembered` (Illusionist's Gambit's
        // Effect). Without this the chain would be offered nothing to act on.
        bool carriedFromChain = false;
        if (spec.rememberParts.isEmpty() && ctx.remembered && ctx.remembered->produced) {
            for (Server_Card *card : ctx.remembered->cards) {
                addCard(card);
            }
            carriedFromChain = true;
        }
        // The condition reads the cards the chain remembered when the trigger carries none of its own: "if a land was
        // put onto the battlefield this way". Without them the trigger is not registered.
        QList<Server_Card *> judged = cards;
        if (spec.conditionOnChain) {
            if (!ctx.remembered || !ctx.remembered->produced) {
                const QString reason =
                    QStringLiteral("this delayed trigger's condition reads cards remembered by another effect, which "
                                   "the server doesn't keep; do it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            judged = ctx.remembered->cards;
        }
        // A bare `ConditionPresent$`: the condition reads every card in its zone (Battlefield by default), not the
        // carried ones ("if you control a Wizard").
        const QString conditionZone =
            spec.conditionOnZone
                ? serverZoneName(spec.conditionZone.isEmpty() ? QStringLiteral("Battlefield") : spec.conditionZone)
                : (spec.conditionZone.isEmpty() ? QString() : serverZoneName(spec.conditionZone));
        if (spec.conditionOnZone) {
            judged.clear();
            for (auto *each : ctx.game->getPlayers()) {
                if (conditionZone == QLatin1String(ZoneNames::TABLE)) {
                    // PHASING: the battlefield is walked through permanentsOf, leaving phased-out permanents out.
                    if (const auto *player = qobject_cast<Server_Player *>(each)) {
                        judged.append(serverrules::permanentsOf(player));
                    }
                } else if (const Server_CardZone *zone = each->getZones().value(conditionZone)) {
                    judged.append(zone->getCards());
                }
            }
        }
        // `ConditionZone$`: a carried card is judged only where the condition looks for it ("if it's still on the
        // battlefield"). A card in another zone fails the condition. A card an earlier link of this resolve plans to
        // move is judged in the zone it is going to, since the plan runs before that link moves it.
        const auto inConditionZone = [&](const Server_Card *card) {
            if (conditionZone.isEmpty()) {
                return true;
            }
            QString zone = card->getZone() ? card->getZone()->getName() : QString();
            if (ctx.leaving(card)) {
                const QString destination = ctx.leavingDestination ? ctx.leavingDestination(card) : QString();
                zone = destination == ZoneNames::TABLE ? QString(ZoneNames::TABLE) : destination;
            }
            return zone == conditionZone;
        };
        if (!spec.conditionSelector.isEmpty() || !conditionZone.isEmpty()) {
            const rules::ValidSelector condition = rules::ValidSelector::parse(spec.conditionSelector);
            bool anyMatch = false;
            bool anyUnknown = false;
            for (Server_Card *card : judged) {
                if (!inConditionZone(card)) {
                    continue;
                }
                if (spec.conditionSelector.isEmpty()) { // `ConditionPresent$ Card`: any carried card in the zone
                    anyMatch = true;
                    continue;
                }
                const bool mine = card->getZone() && card->getZone()->getPlayer() == ctx.caster;
                const rules::Match match = condition.matches(serverrules::factsOf(*ctx.library, card, mine));
                anyUnknown = anyUnknown || match == rules::Match::Unknown;
                anyMatch = anyMatch || match == rules::Match::Yes;
            }
            // One match is enough (GE1); an unreadable card matters only when nothing else matched.
            if (!anyMatch && anyUnknown) {
                const QString reason =
                    QStringLiteral("can't tell whether this delayed trigger's condition holds; do it by hand");
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            if (!anyMatch) {
                judged.clear();
                cards.clear(); // the condition fails: nothing is registered
            }
        }
        if (spec.conditionOnZone && judged.isEmpty()) {
            return {}; // the zone condition fails (`judged` was cleared above): nothing is registered
        }
        if (spec.conditionOnZone && spec.rememberNumber && !spec.rememberObjects.isEmpty() && cards.isEmpty() &&
            (!ctx.remembered || !ctx.remembered->amount)) {
            return {}; // nothing was countered, so there is no number to carry: the trigger would add nothing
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
                gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api,
                                       reason, QStringLiteral("resolve"));
                return reason;
            }
            rememberedPlayerIds.append(defined->getPlayerId());
        }
        // The Phase filter waits for a remembered player (`ValidPlayer$ Player.IsTriggerRemembered`): a link whose
        // target was a card carries none, and the trigger would never fire.
        const QString validPlayer = link.param(QStringLiteral("ValidPlayer")).trimmed();
        if ((validPlayer == QLatin1String("Player.IsRemembered") ||
             validPlayer == QLatin1String("Player.IsTriggerRemembered")) &&
            rememberedPlayerIds.isEmpty()) {
            const QString reason =
                QStringLiteral("this delayed trigger waits for a remembered player, and the link carried none; do it "
                               "by hand");
            gaplog::noteResolveGap(ctx.game, QStringLiteral("refused:resolve"), nameOf(ctx.spell), {}, link.api, reason,
                                   QStringLiteral("resolve"));
            return reason;
        }

        EffectStatic entry;
        entry.controllerId = ctx.caster->getPlayerId();
        entry.sourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        if (source->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            entry.sourceZoneChanges = source->getZoneChanges(); // tells a source that left and came back
        }
        entry.triggers = {spec.svar};
        entry.delayed = true;
        entry.duration = spec.thisTurn ? serverrules::Duration() : serverrules::Duration::permanent();
        entry.armed = !spec.nextTurn;
        // SPAWNER-REF: the trigger that made this delayed trigger, so a `Spawner>` subject in its chain can read
        // its record later. A delayed trigger made while resolving another one inherits its spawner record (the
        // chain still means the same original event).
        if (ctx.spell && ctx.spell->isOfferedTrigger()) {
            entry.spawnerEvent = std::make_shared<const TriggerEventRecord>(
                ctx.spell->hasSpawnerEvent() ? ctx.spell->getSpawnerEvent() : ctx.spell->getOfferedEvent());
        }
        // A player carried by a player part of `RememberObjects$` (or a defined targeted player) is kept apart from
        // the remembered cards: a link may carry both.
        entry.remembers = spec.remembersCards() || carriedFromChain;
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
        out.effects.append(std::make_shared<DelayedTriggerEffect>(ctx.game, entry, cards, fromEvent, spec.stackable));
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
