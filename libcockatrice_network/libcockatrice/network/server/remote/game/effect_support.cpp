#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support_counter_mill.h"
#include "effect_support_identity.h"
#include "effect_support_replacement_gates.h"
#include "effect_support_utils.h"
#include "server_annotation.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prompt.h"
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

effectsupport::ObjectState effectsupport::objectState(const Server_Card *card, int recordedZoneChanges)
{
    if (!card || recordedZoneChanges < 0) {
        return ObjectState::Unknown;
    }
    if (!card->getZone()) {
        return ObjectState::Gone; // a retired token, or a card no longer in any zone
    }
    return card->getZoneChanges() == recordedZoneChanges ? ObjectState::Same : ObjectState::Gone;
}

effectsupport::ObjectState effectsupport::offeredSourceState(const Server_Card *spell)
{
    if (!spell || !spell->isOfferedTrigger()) {
        return ObjectState::Unknown;
    }
    const int recorded = spell->getOfferedSourceZoneChanges();
    if (recorded < 0) {
        return ObjectState::Unknown;
    }
    const Server_Card *source = spell->getOfferedTriggerSource();
    if (!source || !source->getZone()) {
        return ObjectState::Gone; // it was recorded and has ceased to exist (a token, deleted or about to be)
    }
    return objectState(source, recorded);
}

int effectsupport::zoneChangesAsSource(const Server_Card *spell, const Server_Card *host)
{
    if (spell && (spell->isOfferedTrigger() || spell->isOfferedAbility()) && spell->getOfferedTriggerSource() == host &&
        spell->getOfferedSourceZoneChanges() >= 0) {
        return spell->getOfferedSourceZoneChanges();
    }
    return host->getZoneChanges();
}

bool effectsupport::sourceStaysOnBattlefield(const EffectPlanContext &ctx)
{
    const Server_Card *host = ctx.sourcePermanent;
    return host && host->getZone() && host->getZone()->getName() == QLatin1String(ZoneNames::TABLE) &&
           host->getZoneChanges() == zoneChangesAsSource(ctx.spell, host);
}

Server_Card *effectsupport::triggerSourceFor(const Server_Card *spell)
{
    if (!spell || !spell->isOfferedTrigger()) {
        return nullptr;
    }
    Server_Card *source = spell->getOfferedTriggerSource();
    const int recorded = spell->getOfferedSourceZoneChanges();
    if (!source || recorded < 0 || !source->getZone()) {
        return nullptr;
    }
    if (source->getZoneChanges() == recorded) {
        return source; // still the same object
    }
    // A source that was a battlefield permanent when the trigger was offered is found in its new zone only as the
    // object it became on leaving (one zone change). Any further move is a different object (CR 400.7).
    const QString &zone = source->getZone()->getName();
    if (spell->isOfferedSourceOnBattlefield() && source->getZoneChanges() == recorded + 1 &&
        zone != QLatin1String(ZoneNames::TABLE) && zone != QLatin1String(ZoneNames::STACK)) {
        return source;
    }
    return nullptr;
}

Server_Card *effectsupport::departedOfferedSource(const Server_Card *spell)
{
    if (offeredSourceState(spell) != ObjectState::Gone) {
        return nullptr;
    }
    return triggerSourceFor(spell);
}

Server_Card *effectsupport::scriptSourceOf(const EffectPlanContext &ctx)
{
    if (!ctx.spell || !ctx.spell->isOfferedTrigger()) {
        return ctx.spell ? ctx.spell : ctx.sourcePermanent;
    }
    if (ctx.sourcePermanent) {
        return ctx.sourcePermanent;
    }
    if (rules::isEffectTriggerOffer(ctx.spell->getOfferedTrigger())) {
        return nullptr;
    }
    if (Server_Card *departed = departedOfferedSource(ctx.spell)) {
        return departed;
    }
    // DELAYED-REFS: a "when this dies" offer names no source permanent: its source is the event's own card.
    const TriggerEventRecord &event = ctx.spell->getOfferedEvent();
    if (!event.cardIsSource && offeredSourceState(ctx.spell) == ObjectState::Gone) {
        return nullptr; // the event is about another card, which may only share the source's name
    }
    Server_Card *left = event.newCardPtr();
    return left && left->getName() == ctx.spell->getName() ? left : nullptr;
}

bool effectsupport::bindDelayedTriggerSource(const EffectPlanContext &ctx,
                                             const QMap<QString, QString> &svars,
                                             const QString &svar,
                                             EffectStatic &entry)
{
    if (!ctx.caster || !ctx.library || !ctx.spell || svar.isEmpty() || !svars.contains(svar)) {
        return false;
    }
    const auto holdsLine = [&](const rules::CardFace *face) {
        return face && face->svars.value(svar) == svars.value(svar);
    };
    const auto describe = [&entry](const Server_Card *card) {
        entry.detachedSource = true; // the entry outlives the card
        entry.sourceName = !card->getCopyOf().isEmpty() ? card->getCopyOf() : card->getName();
        entry.sourceProviderId = card->getProviderId();
        entry.sourceActiveFace = card->getActiveFace();
        entry.sourceCopyOf = card->getCopyOf();
        entry.sourceTokenScript = card->getTokenScript();
    };
    Server_Card *source = scriptSourceOf(ctx);
    const Server_CardZone *zone = source ? source->getZone() : nullptr;
    const bool present = zone && zone->getPlayer();
    if (present) {
        entry.sourcePlayerId = zone->getPlayer()->getPlayerId();
        entry.sourceCardId = source->getId();
        entry.sourceCard = source;
        entry.sourceSerial = source->getSerial();
        entry.sourceObject = source;
        entry.sourceRecorded = true;
        if (zone->getName() == QLatin1String(ZoneNames::TABLE)) {
            entry.sourceZoneChanges = source->getZoneChanges(); // tells a source that left and came back
        }
        const bool departed = source != ctx.spell && source != ctx.sourcePermanent;
        if (!departed || source->getName() != ctx.spell->getName()) {
            describe(source);
            return holdsLine(serverrules::printedFaceOf(*ctx.library, source));
        }
    } else {
        entry.sourcePlayerId = ctx.caster->getPlayerId();
        entry.sourceCardId = -1;
    }
    // The ability on the stack names its source and the face that was up. A card that left no longer shows that face,
    // and may come back as a copy of something else, so the entry keeps the face.
    describe(ctx.spell);
    const rules::CardFace *face = serverrules::detachedFaceOf(*ctx.library, entry);
    if (!holdsLine(face)) {
        return false;
    }
    if (present) {
        entry.faceScript = entry.sourceName;
        entry.faceName = face->name;
    }
    return true;
}

Event_GameLogNotice effecthandlers::makeNotice(Event_GameLogNotice::NoticeType type,
                                               const QString &cardName,
                                               const QString &reason,
                                               std::optional<int> value,
                                               int cardId,
                                               const char *zone)
{
    Event_GameLogNotice notice;
    notice.set_notice_type(type);
    if (cardId != effecthandlers::kNoticeCardIdUnset) {
        notice.set_card_id(cardId);
    }
    notice.set_card_name(cardName.toStdString());
    if (zone && *zone) {
        notice.set_zone_name(zone);
    }
    if (value) {
        notice.set_value(*value);
    }
    notice.set_reason(reason.toStdString());
    return notice;
}

void effecthandlers::notice(GameEventStorage &ges,
                            int playerId,
                            Event_GameLogNotice::NoticeType type,
                            const QString &cardName,
                            const QString &reason,
                            std::optional<int> value,
                            int cardId,
                            const char *zone)
{
    ges.enqueueGameEvent(makeNotice(type, cardName, reason, value, cardId, zone), playerId);
}

namespace effectsupport
{
QString stackKindOf(const Server_Card *card)
{
    if (card->isOfferedAbility()) { // first: isOfferedTrigger() is true for an activated ability too
        return QStringLiteral("Activated");
    }
    if (card->isOfferedTrigger()) {
        return QStringLiteral("Triggered");
    }
    return QStringLiteral("Spell");
}

void sendAnnotation(GameEventStorage &ges, int playerId, Server_CardZone *zone, Server_Card *card, const QString &text)
{
    // setCardAttrHelper refuses annotations outside the table and the stack, so the event is sent by hand.
    card->setAnnotation(text);
    Event_SetCardAttr event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    event.set_attribute(AttrAnnotation);
    event.set_attr_value(text.toStdString());
    setAnnotationFields(event, zone->getPlayer()->getGame(), *card, text);
    ges.enqueueGameEvent(event, playerId);
}

bool valueInBound(const QString &op, int value, int n)
{
    return op == QLatin1String("LE")   ? value <= n
           : op == QLatin1String("LT") ? value < n
           : op == QLatin1String("GE") ? value >= n
           : op == QLatin1String("GT") ? value > n
                                       : value == n;
}

QStringList cardRefs(const QList<Server_Card *> &cards)
{
    QStringList refs;
    for (const Server_Card *card : cards) {
        Server_CardZone *zone = card->getZone();
        auto *holder = zone ? qobject_cast<Server_Player *>(zone->getPlayer()) : nullptr;
        if (holder) {
            refs.append(QStringLiteral("%1/%2/%3").arg(holder->getPlayerId()).arg(zone->getName()).arg(card->getId()));
        }
    }
    return refs;
}

QList<Server_Card *> cardsFromRefs(Server_Game *game, const QStringList &refs)
{
    QList<Server_Card *> cards;
    for (const QString &ref : refs) {
        const QStringList parts = ref.split(QLatin1Char('/'));
        Server_Player *p = findLivePlayer(game, parts.value(0).toInt());
        Server_CardZone *zone = p ? p->getZones().value(parts.value(1)) : nullptr;
        Server_Card *card = nullptr;
        if (zone && zone->getType() == ServerInfo_Zone::HiddenZone) {
            // Q3b1: a library is a hidden zone, where getCard() takes a position, not an id.
            for (Server_Card *candidate : zone->getCards()) {
                if (candidate->getId() == parts.value(2).toInt()) {
                    card = candidate;
                    break;
                }
            }
        } else if (zone) {
            card = zone->getCard(parts.value(2).toInt());
        }
        if (card) {
            cards.append(card);
        }
    }
    return cards;
}

QString targetedPlayerRefusal(const QList<EffectTarget> &targets, const QString &form)
{
    bool hasCard = false;
    for (const EffectTarget &each : targets) {
        if (each.player) {
            return {};
        }
        hasCard = hasCard || each.card;
    }
    if (hasCard) {
        return QStringLiteral("Defined$ %1 names a player, but the earlier target is a card").arg(form);
    }
    return {};
}

QString liveSubjects(const EffectPlanContext &ctx,
                     const QList<EffectTarget> &in,
                     LeavingPolicy policy,
                     const QString &verb,
                     QList<EffectTarget> &kept)
{
    QList<EffectTarget> result;
    for (const EffectTarget &each : in) {
        if (each.card && ctx.leaving(each.card)) {
            if (policy == LeavingPolicy::Refuse) {
                return QStringLiteral("%1 is leaving the battlefield; %2 by hand").arg(nameOf(each.card), verb);
            }
            continue;
        }
        result.append(each);
    }
    kept = result;
    return {};
}

QList<Server_Card *> liveCards(const EffectPlanContext &ctx, const QList<Server_Card *> &in)
{
    QList<Server_Card *> result;
    for (Server_Card *card : in) {
        if (!ctx.leaving(card)) {
            result.append(card);
        }
    }
    return result;
}

QList<Server_Card *> livePermanentsOf(const EffectPlanContext &ctx, const Server_Player *player)
{
    return liveCards(ctx, serverrules::permanentsOf(player));
}

bool pickManaValue(const EffectPlanContext &ctx, const Server_Card *card, int &value)
{
    if (!ctx.library) {
        return false;
    }
    if (card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty() && !card->getFaceDown()) {
        const auto lookup = ctx.library->find(card->getName());
        const Server_CardZone *zone = card->getZone();
        const bool onTable = zone && zone->getName() == QLatin1String(ZoneNames::TABLE);
        if (lookup && lookup.script->faces.size() == 2 &&
            (lookup.script->alternateMode == QLatin1String("DoubleFaced") ||
             (lookup.script->alternateMode == QLatin1String("Modal") && !onTable))) {
            value = rules::ManaCost::parse(lookup.script->faces[0].manaCost).manaValue();
            return true;
        }
    }
    const rules::CardFacts facts = serverrules::factsOf(*ctx.library, card, true);
    value = facts.cmc;
    return facts.cmcKnown;
}

bool budgetPromptByManaValue(PromptSpec &prompt,
                             int limit,
                             const EffectPlanContext &ctx,
                             const QList<Server_Card *> &cards)
{
    QList<int> weights;
    for (int i = 0; i < prompt.options.size() && i < cards.size(); ++i) {
        int w = 0;
        if (!pickManaValue(ctx, cards[i], w)) {
            return false;
        }
        weights.append(w);
    }
    prompt.budget = limit;
    prompt.budgeted = true;
    for (int i = 0; i < weights.size(); ++i) {
        prompt.options[i].weight = weights[i];
    }
    return true;
}
} // namespace effectsupport

namespace effecthandlers
{
int addCounters(GameEventStorage &ges,
                Server_Player *controller,
                Server_CardZone *table,
                Server_Card *card,
                const QString &counterType,
                int delta,
                const CounterCause &cause,
                QList<ResolveUndoStep> *undoSteps,
                bool asItEnters,
                bool byGameRule,
                bool amountReplaced)
{
    if (delta <= 0) {
        return 0;
    }
    // A counter line about these counters that the server can't apply leaves them to the players, with a notice. The
    // lines it can apply are applied below, unless the caller already did (@p amountReplaced).
    if (Server_Game *game = controller->getGame()) {
        Server_Room *room = game->getRoom();
        if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
            effectsupport::CounterPlacement placement = effectsupport::CounterPlacement::onCard(
                card, controller, counterType, cause.placer ? cause.placer : controller, cause.ability);
            if (asItEnters) {
                placement.entering = enteringWith(game, card);
            }
            placement.byGameRule = byGameRule;
            placement.trigger = cause.trigger;
            const effectsupport::EventGateResult gate =
                effectsupport::counterGate(game, *library, serverrules::livePlayers(game), placement, card->getName(),
                                           {}, QStringLiteral("enter"));
            if (!gate.allowed()) {
                notice(ges, controller->getPlayerId(), Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, nameOf(card),
                       QStringLiteral("%1 changes how counters are put; put the %2 %3 counter(s) on %4 by hand")
                           .arg(nameOf(gate.blockedBy))
                           .arg(delta)
                           .arg(Server_Card::normalizeCounterType(counterType), nameOf(card)),
                       0, card->getId(), ZoneNames::TABLE);
                return 0;
            }
            // COUNTER-REPLACE (CR 614.1, 122.6): Hardened Scales, Doubling Season, a Solemnity stop. The one place a
            // put of counters is replaced.
            if (!amountReplaced && game->getAutomateCardEffects()) {
                delta = effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), placement, delta);
            }
        }
    }
    if (delta <= 0) {
        return 0;
    }
    const int before = card->getCounter(card->counterIdForType(counterType));
    bool changed = false;
    if (undoSteps) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::CardCounter;
        step.playerId = controller->getPlayerId();
        changed = mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType,
                                                 before + delta, &step);
        if (changed) {
            undoSteps->append(step);
        }
    } else {
        changed =
            mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, counterType, before + delta);
    }
    if (changed && controller->getGame()) {
        serverrules::invalidateActiveEvalCache(controller->getGame());
    }
    return changed ? delta : 0;
}

int addCountersById(GameEventStorage &ges,
                    Server_Player *controller,
                    Server_Card *card,
                    int counterId,
                    int delta,
                    const CounterCause &cause)
{
    if (delta <= 0) {
        return 0;
    }
    if (Server_Game *game = controller->getGame()) {
        Server_Room *room = game->getRoom();
        if (const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr) {
            effectsupport::CounterPlacement placement = effectsupport::CounterPlacement::moreOf(
                card, controller, counterId, cause.placer ? cause.placer : controller, cause.ability);
            placement.trigger = cause.trigger;
            const effectsupport::EventGateResult gate =
                effectsupport::counterGate(game, *library, serverrules::livePlayers(game), placement, card->getName(),
                                           {}, QStringLiteral("resolve"));
            if (!gate.allowed()) {
                const QString kind = effectsupport::counterKindOf(card, counterId);
                notice(ges, controller->getPlayerId(), Event_GameLogNotice::CARD_PARTIALLY_RESOLVED, nameOf(card),
                       QStringLiteral("%1 changes how counters are put; put %2 more of the %3 counter on %4 by hand")
                           .arg(nameOf(gate.blockedBy))
                           .arg(delta)
                           .arg(kind.isEmpty() ? QStringLiteral("unnamed") : kind, nameOf(card)),
                       0, card->getId(), ZoneNames::TABLE);
                return 0;
            }
            if (game->getAutomateCardEffects()) {
                delta = effectsupport::replacedCounterCount(*library, serverrules::livePlayers(game), placement, delta);
            }
        }
    }
    if (delta <= 0) {
        return 0;
    }
    const int before = card->getCounter(counterId);
    Command_SetCardCounter cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_counter_id(counterId);
    cmd.set_counter_value(before + delta);
    ResponseContainer rc(0);
    controller->cmdSetCardCounter(cmd, rc, ges);
    return card->getCounter(counterId) - before;
}

int removeCounters(GameEventStorage &ges,
                   Server_AbstractPlayer *controller,
                   Server_CardZone *zone,
                   Server_Card *card,
                   const QString &counterType,
                   int amount,
                   QList<ResolveUndoStep> *undoSteps,
                   bool raiseTrigger)
{
    if (!card) {
        return 0;
    }
    return removeCounters(ges, controller, zone, card, card->counterIdForType(counterType), amount, undoSteps,
                          raiseTrigger);
}

int removeCounters(GameEventStorage &ges,
                   Server_AbstractPlayer *controller,
                   Server_CardZone *zone,
                   Server_Card *card,
                   int counterId,
                   int amount,
                   QList<ResolveUndoStep> *undoSteps,
                   bool raiseTrigger)
{
    if (amount <= 0 || !controller || !zone || !card || counterId < 0) {
        return 0;
    }
    const int before = card->getCounter(counterId);
    const int take = qMin(before, amount);
    if (take <= 0) {
        return 0;
    }
    // mutators::setCardCounter drops the evaluation cache and notes the removal triggers for the change. The kind is
    // read by id, so a counter with no name (a manual colour counter) or a name the client chose comes off too.
    const QString type = card->getCounterType(counterId);
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::CardCounter;
    step.playerId = controller->getPlayerId();
    step.counterIdExact = true;
    if (zone->getName() != QLatin1String(ZoneNames::TABLE)) {
        step.counterZone = zone->getName(); // undo finds a card outside the battlefield there
    }
    if (!mutators::setCardCounter(ges, controller->getPlayerId(), zone, card, counterId, type, before - take,
                                  undoSteps ? &step : nullptr, raiseTrigger)) {
        return 0;
    }
    if (undoSteps) {
        undoSteps->append(step);
    }
    return take;
}
} // namespace effecthandlers
