// Trigger offer lifecycle: damage events, withdrawing and merging offers, split out of effect_support.cpp (#4657).

#include "../server.h"
#include "../server_room.h"
#include "defined_resolver.h"
#include "effect_support.h"
#include "effect_support_internal.h"
#include "effects/exiled_with.h"
#include "effects/link_condition_gate.h"
#include "effects/replacement_order.h"
#include "left_effects.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_counter.h"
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
#include "server_response_containers.h"
#include "server_rules_support.h"

#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <algorithm>
#include <array>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/cant_prevent_static.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/optional_attack_cost.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/triggers/chapter.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <optional>
#include <set>

using serverrules::faceOf;

namespace effectsupport
{
TriggerEvent damageEvent(const rules::CardScriptLibrary &library,
                         Server_Card *source,
                         int sourceController,
                         Server_Player *victim,
                         Server_Card *victimCard,
                         bool combat,
                         bool sourceAttacking,
                         int amount)
{
    Server_Game *game = victim ? victim->getGame() : nullptr;
    if (!game && source && source->getZone() && source->getZone()->getPlayer()) {
        game = source->getZone()->getPlayer()->getGame();
    }
    std::optional<serverrules::BoardEvalScope> evalScope;
    if (game) {
        evalScope.emplace(game, library);
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::DamageDone;
    event.eventAmount = amount;
    event.subject = source;
    event.damageSourceZoneChanges = source->getZoneChanges();
    serverrules::applyPublicIdentity(event, source);
    event.controllerId = sourceController;
    event.ownerId = source->getOwnerPlayerId();
    event.facts = serverrules::factsOf(library, source, true, true);
    event.facts.attacking = sourceAttacking;
    event.damagedPlayerId = victim->getPlayerId();
    // The damaged player, or the controller of the damaged permanent: `Defined$ TriggeredDefendingPlayer`
    // reads it from the offer's record (the attack events fill the same field).
    event.defenderPlayerId = victim->getPlayerId();
    event.combatDamage = combat;
    if (combat && game) {
        event.turnPlayerId = game->getActivePlayer(); // the attacking player (Defined$ AttackingPlayer)
    }
    if (victimCard) {
        event.damagedCard = victimCard;
        event.damagedZoneChanges = victimCard->getZoneChanges();
        event.damagedMarkedAtEvent = victimCard->getDamage();
        event.damagedFacts = serverrules::factsOf(library, victimCard, false);
    } else {
        event.damageToPlayer = true;
    }
    return event;
}

void applyTriggeredTargetFacts(rules::CardFacts &facts, const Server_Card *offer, int controllerId)
{
    if (offer && offer->isOfferedTrigger()) {
        const TriggerEventRecord &event = offer->getOfferedEvent();
        // CONTROLLER-REFS: the controllers `ControlledBy TriggeredCardController` / `TriggeredTargetController` /
        // `TriggeredSourceSAController` name. -1 stays unknown, never a guessed player.
        facts.triggeredCardControllerId = event.cardController;
        facts.triggeredSourceControllerId = event.damageSourceController;
        if (event.damagedPlayer >= 0) {
            facts.triggeredTargetControllerId = event.damagedPlayer;
        } else if (Server_Card *damaged = event.damagedCardPtr();
                   damaged && damaged->getZone() && damaged->getZone()->getPlayer() &&
                   // Only a permanent still on the table has a controller to read: a card that died to the damage
                   // sits in its owner's graveyard, which would name the owner (Kusari-Gama on a stolen blocker).
                   damaged->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            facts.triggeredTargetControllerId = damaged->getZone()->getPlayer()->getPlayerId();
        }
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().damagedPlayer >= 0) {
        facts.triggeredTargetKnown = true;
        facts.controlledByTriggeredTarget = offer->getOfferedEvent().damagedPlayer == controllerId;
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().defendingPlayer >= 0) {
        facts.triggeredDefenderKnown = true;
        facts.controlledByTriggeredDefender = offer->getOfferedEvent().defendingPlayer == controllerId;
        // COMBAT-REFS: `TriggeredAttackedTarget` names the attacked player, which `attacking <spec>` reads.
        facts.ownedBy.triggeredDefender = offer->getOfferedEvent().defendingPlayer;
    }
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().player >= 0) {
        facts.triggeredPlayerKnown = true;
        facts.controlledByTriggeredPlayer = offer->getOfferedEvent().player == controllerId;
    }
    // `ControlledBy TriggeredAttackingPlayer`: the controller of the attacker the trigger carries.
    if (offer && offer->isOfferedTrigger() && offer->getOfferedEvent().attackerController >= 0) {
        facts.triggeredAttackerKnown = true;
        facts.controlledByTriggeredAttacker = offer->getOfferedEvent().attackerController == controllerId;
    }
    // A reflexive trigger (`ImmediateTrigger`) carries the players of the trigger that spawned it: `Spawner>...`.
    if (offer && offer->isOfferedTrigger() && offer->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
        const TriggerEventRecord &event = offer->getOfferedEvent();
        facts.ownedBy.spawnerTarget = event.damagedPlayer;
        facts.ownedBy.spawnerDefender = event.defendingPlayer;
        facts.ownedBy.spawnerPlayer = event.player;
        if (event.damagedPlayer >= 0) {
            facts.spawnerTargetKnown = true;
            facts.controlledBySpawnerTarget = event.damagedPlayer == controllerId;
        }
        if (event.defendingPlayer >= 0) {
            facts.spawnerDefenderKnown = true;
            facts.controlledBySpawnerDefender = event.defendingPlayer == controllerId;
        }
        if (event.player >= 0) {
            facts.spawnerPlayerKnown = true;
            facts.controlledBySpawnerPlayer = event.player == controllerId;
        }
    }
}

QList<QPair<int, int>> offerDamage(Server_Game *game, QList<TriggerEvent> events, GameEventStorage &ges)
{
    QList<QPair<int, int>> created;
    if (events.isEmpty() || !game->getAutomateCardEffects()) {
        return created;
    }
    // CR 120.4a: damage beyond what a creature's toughness takes is excess. The marked damage is on the creature by
    // now, so what this deal added past its toughness is the excess; a second hit on the same creature in the batch
    // only counts what the first left over. The excess is its own event (`excessDamage`), seen only by ExcessDamage
    // watchers and never tallied as damage again.
    QList<TriggerEvent> excessEvents;
    const auto hasWatcher = [game]() {
        Server_Room *room = game->getRoom();
        const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
        if (!library) {
            return false;
        }
        for (Server_Player *owner : serverrules::livePlayers(game)) {
            for (const Server_Card *card : serverrules::permanentsOf(owner)) {
                const rules::CardFace *face = serverrules::faceOf(*library, card);
                if (face &&
                    std::any_of(face->triggers.cbegin(), face->triggers.cend(),
                                [](const rules::ScriptAbility &t) { return t.api == QLatin1String("ExcessDamage"); })) {
                    return true;
                }
            }
        }
        return false;
    };
    QHash<const QObject *, int> batchDamage; // per damaged creature: this deal's damage, then what is left to place
    for (const TriggerEvent &event : events) {
        if (!event.damageToPlayer && event.damagedCard && event.eventAmount > 0 && event.damagedFacts.powerKnown) {
            batchDamage[event.damagedCard.data()] += event.eventAmount;
        }
    }
    // The marked damage once this deal is in: the card's own count, unless it died meanwhile (a death clears it),
    // then the largest count an event saw.
    QHash<const QObject *, int> marked;
    for (const TriggerEvent &event : events) {
        const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
        if (event.damageToPlayer || !victim) {
            continue;
        }
        int &best = marked[victim];
        best = qMax(best, event.damagedMarkedAtEvent);
        if (victim->getZoneChanges() == event.damagedZoneChanges) {
            best = qMax(best, victim->getDamage());
        }
    }
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library =
        room && room->getServer() ? room->getServer()->getCardScriptLibrary() : nullptr;
    QHash<const QObject *, int> placed;       // per damaged creature: damage placed so far, beyond what it had before
    QHash<const QObject *, bool> lethalTaken; // whether an earlier event of this deal already dealt lethal damage
    for (const TriggerEvent &event : events) {
        const auto *victim = qobject_cast<const Server_Card *>(event.damagedCard.data());
        if (event.damageToPlayer || !victim || event.eventAmount <= 0 || event.excessDamage || !library) {
            continue;
        }
        if (!event.damagedFacts.powerKnown) {
            // The excess can't be judged without the toughness, so an ExcessDamage watcher would silently miss it:
            // report it, but only when such a watcher is actually in play and the victim is a creature.
            if (!hasWatcher() || !event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
                continue;
            }
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:excess-damage-toughness-unknown"), victim->getName(), {},
                QStringLiteral("ExcessDamage"),
                QStringLiteral("the toughness of %1 is not known; resolve it by hand").arg(victim->getName()),
                QStringLiteral("offerDamage"));
            continue;
        }
        const bool deathtouchSource =
            event.facts.keywordsKnown && effectsupport::keywordDamageOf(event.facts.keywords).deathtouch;
        if (!event.facts.keywordsKnown && hasWatcher() &&
            event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:excess-damage-keywords-unknown"), victim->getName(), {},
                QStringLiteral("ExcessDamage"),
                QStringLiteral("the keywords of %1 are not known; resolve it by hand").arg(event.name),
                QStringLiteral("offerDamage"));
            continue;
        }
        const int before = qMax(0, marked.value(victim) - batchDamage.value(victim)) + placed.value(victim);
        const creaturedamage::LethalLeft lethal = creaturedamage::lethalLeft(
            *library, victim, deathtouchSource, before, 0, lethalTaken.value(victim), &event.damagedFacts);
        if (lethal.status == creaturedamage::LethalLeftStatus::Unknown) {
            if (hasWatcher() && event.damagedFacts.types.contains(QStringLiteral("Creature"))) {
                gaplog::noteResolveGap(game, QStringLiteral("refused:excess-damage-toughness-unknown"),
                                       victim->getName(), {}, QStringLiteral("ExcessDamage"), lethal.reason,
                                       QStringLiteral("offerDamage"));
            }
            continue;
        }
        placed[victim] += event.eventAmount;
        const int excess =
            lethal.status == creaturedamage::LethalLeftStatus::Known ? qMax(0, event.eventAmount - lethal.left) : 0;
        if (lethal.status == creaturedamage::LethalLeftStatus::Known &&
            (lethal.left == 0 || event.eventAmount >= lethal.left)) {
            lethalTaken[victim] = true;
        }
        if (excess > 0) {
            TriggerEvent extra = event;
            extra.excessDamage = true;
            extra.eventAmount = excess;
            excessEvents.append(extra);
        }
    }
    for (TriggerEvent &event : events) {
        event.damageBatch = 1; // one simultaneous deal
    }
    for (TriggerEvent &event : excessEvents) {
        event.damageBatch = 1;
        events.append(event);
    }
    ::offerTriggers(game, events, ges, &created);
    return created;
}

void refreshOfferGroupText(Server_AbstractPlayer *owner, Server_Card *offer, GameEventStorage &ges)
{
    static const QRegularExpression countSuffix(QStringLiteral(" x\\d+$"));
    QString text = offer->getAnnotation();
    text.remove(countSuffix);
    if (offer->getOfferCount() > 1) {
        const QString suffix = QStringLiteral(" x%1").arg(offer->getOfferCount());
        text = text.left(MAX_TEXT_LENGTH - suffix.size()) + suffix;
    }
    if (text != offer->getAnnotation()) {
        owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::STACK, offer->getId(), AttrAnnotation, text);
    }
}

namespace
{
/// Gives back the ActivationLimit$ use that one member of @p card's counted offer took (see withdrawOffers).
void giveBackUse(const Server_Card *card, Server_Card *source)
{
    const int key = card->getOfferedTrigger() == rules::kGrantedTriggerOffer
                        ? grantedActivationKey(card->getName(), card->getOfferedTriggerSvar())
                        : rules::TriggerSpec::activationKey(card->getOfferedTrigger());
    if (source && source->getActivationCount(key, card->getActivationCountedEpoch()) > 0) {
        source->addActivation(key, card->getActivationCountedEpoch(), -1);
    }
}

/// @p releaseId: the id waits for a redo of the undone command; a merge does not release it, because members that came
/// from this token still name it. Returns the released id, or -1 when it was not released.
int removeOfferToken(Server_Player *owner, Server_Card *card, GameEventStorage &ges, bool releaseId = true)
{
    Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
    const int offerId = card->getId();
    CardToMove move;
    move.set_card_id(offerId);
    mutators::moveCard(owner, ges, stack, {&move}, owner->getZones().value(ZoneNames::GRAVE), 0, 0);
    return releaseId ? offerId : -1;
}
} // namespace

void withdrawOffers(Server_Game *game, const QList<QPair<int, int>> &offers, GameEventStorage &ges, bool keepUse)
{
    // An undo runs records last first, and the redo runs them first first: the ids this record's offers had go in
    // front of ids an earlier undo released, as one group in the order the offers were made.
    QHash<Server_Player *, QList<QPair<int, int>>> releasedByOwner; // owner -> (position in offers, token id)
    const auto noteReleased = [&](Server_Player *owner, int offerIndex, int releasedId) {
        if (!owner || releasedId < 0) {
            return;
        }
        int position = offerIndex;
        for (int k = 0; k < offers.size(); ++k) {
            if (offers.at(k).first == owner->getPlayerId() && offers.at(k).second == releasedId) {
                position = k;
                break;
            }
        }
        releasedByOwner[owner].append({position, releasedId});
    };
    for (int offerIndex = 0; offerIndex < offers.size(); ++offerIndex) {
        const auto &offer = offers.at(offerIndex);
        auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(offer.first));
        Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK) : nullptr;
        Server_Card *card = stack ? stack->getCard(offer.second) : nullptr;
        if (stack && !keepUse && (!card || card->hasMergedOfferMembers())) {
            // A merge moved members of this offer onto another token (or this token took in others): take back only
            // the members this offer made, wherever they are now.
            for (Server_Card *token : stack->getCards()) {
                if (!token->isOfferedTrigger() || token->isOfferedAbility()) {
                    continue;
                }
                QList<OfferedMember> removed;
                const bool someLeft = token->dropOfferedMembersOf(offer.second, removed);
                if (removed.isEmpty()) {
                    continue;
                }
                if (!keepUse && token->isActivationCounted()) {
                    for (const OfferedMember &member : removed) {
                        giveBackUse(token, qobject_cast<Server_Card *>(member.source.data()));
                    }
                }
                if (someLeft) {
                    refreshOfferGroupText(owner, token, ges);
                } else {
                    noteReleased(owner, offerIndex, removeOfferToken(owner, token, ges));
                }
            }
            continue;
        }
        if (!card || !card->isOfferedTrigger()) {
            continue; // resolved or declined already
        }
        if (!keepUse && card->isActivationCounted()) {
            // ACTIVATION-LIMIT: an offer that never resolved or was undone did not happen, so its use goes back.
            giveBackUse(card, card->getOfferedTriggerSource());
            // G1a: every other member of a grouped offer counted a use on its own watcher too.
            for (const OfferedMember &member : card->getOfferedQueue()) {
                giveBackUse(card, qobject_cast<Server_Card *>(member.source.data()));
            }
            if (!card->getOfferedTriggerSource() && !card->getActivationCountedEffectKey().isEmpty()) {
                game->removeEffectOffer(card->getActivationCountedEffectKey(), card->getActivationCountedEpoch());
            }
        }
        noteReleased(owner, offerIndex, removeOfferToken(owner, card, ges));
    }
    for (auto it = releasedByOwner.begin(); it != releasedByOwner.end(); ++it) {
        QList<QPair<int, int>> released = it.value();
        std::sort(released.begin(), released.end(),
                  [](const QPair<int, int> &a, const QPair<int, int> &b) { return a.first < b.first; });
        QList<int> ids;
        ids.reserve(released.size());
        for (const QPair<int, int> &entry : released) {
            ids.append(entry.second);
        }
        it.key()->releaseTokenIdsInCreationOrder(ids);
    }
}

namespace
{
/// Merge: the shape a trigger offer must have to join or take in others, and whether @p a and @p b are the same
/// trigger of the same script.
bool mergeableOffer(const Server_Card *card)
{
    if (!card->isOfferedTrigger() || card->isOfferedAbility()) {
        return false;
    }
    const int index = card->getOfferedTrigger();
    return index < rules::kWardOfferBase || index == rules::kGrantedTriggerOffer;
}

/// An offer whose trigger counts per watcher permanent (ActivationLimit$ / ResolvedLimit$), or that is not an ordinary
/// event trigger (a state trigger, a static run), stays out of merges unless it is from the same watcher.
/// The script face an offer token's trigger line is on (an offer is not a permanent, so faceOf has none for it).
const rules::CardFace *offerFaceOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, card);
    return choice ? &choice.script->faces[choice.face] : nullptr;
}

bool offerNeedsSameWatcher(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (card->isActivationCounted()) {
        return true;
    }
    if (card->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
        return false;
    }
    const rules::CardFace *face = offerFaceOf(library, card);
    if (!face || card->getOfferedTrigger() >= face->triggers.size()) {
        return true; // unknown line: keep it apart
    }
    const rules::ScriptAbility &line = face->triggers[card->getOfferedTrigger()];
    return line.has(QStringLiteral("ActivationLimit")) || line.has(QStringLiteral("GameActivationLimit")) ||
           line.has(QStringLiteral("ResolvedLimit"));
}

bool offerNeverMerges(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (card->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
        return false;
    }
    const rules::CardFace *face = offerFaceOf(library, card);
    if (!face || card->getOfferedTrigger() >= face->triggers.size()) {
        return true;
    }
    const rules::ScriptAbility &line = face->triggers[card->getOfferedTrigger()];
    return line.api == QStringLiteral("Always") || line.has(QStringLiteral("Static"));
}

/// The text of what the trigger @p line does: its Execute$ SVar and every SVar that one leads to.
QString triggerEffectText(const rules::ScriptAbility &line, const rules::CardFace &face)
{
    static const QRegularExpression word(QStringLiteral("\\w+"));
    QStringList names{line.param(QStringLiteral("Execute")).trimmed()};
    QStringList texts;
    for (int i = 0; i < names.size(); ++i) {
        const QString text = face.svars.value(names[i]);
        texts.append(text);
        for (auto it = word.globalMatch(text); it.hasNext();) {
            const QString name = it.next().captured();
            if (face.svars.contains(name) && !names.contains(name)) {
                names.append(name);
            }
        }
    }
    return texts.join(QLatin1Char('\n'));
}

/// What entered, for refreshOfferNames(): its name and the numbers @p effect reads from it. Read from the permanent
/// while it is face up on a battlefield, else as it was when it entered, as the resolver does. A card that entered
/// face down has no such record, so its name stays hidden.
QString enteredLabel(const rules::CardScriptLibrary &library, const TriggerEventRecord &event, const QString &effect)
{
    const Server_Card *card = event.cardPtr();
    QString name;
    rules::CardFacts facts;
    if (card && !card->getFaceDown() && card->getZone() && card->getZone()->getName() == ZoneNames::TABLE) {
        facts = serverrules::factsOf(library, card, true);
        name = serverrules::nameInEffect(library, card);
        if (name.isEmpty()) {
            name = card->getActiveFace().isEmpty() ? card->getName() : card->getActiveFace();
        }
    } else if (event.cardLki) {
        facts = *event.cardLki;
        name = facts.name;
    }
    QStringList parts{name.isEmpty() ? QStringLiteral("a face-down card") : name.remove(QLatin1Char(']'))};
    if (facts.powerKnown && effect.contains(QLatin1String("Card$CardPower"))) {
        parts.append(QStringLiteral("power %1").arg(facts.power));
    }
    if (facts.powerKnown && effect.contains(QLatin1String("Card$CardToughness"))) {
        parts.append(QStringLiteral("toughness %1").arg(facts.toughness));
    }
    if (facts.cmcKnown && effect.contains(QLatin1String("Card$CardManaCost"))) {
        parts.append(QStringLiteral("mana value %1").arg(facts.cmc));
    }
    return parts.join(QStringLiteral(", "));
}
} // namespace

bool triggerNamesEntered(const rules::ScriptAbility &line, const rules::CardFace &face)
{
    return line.api == QLatin1String("ChangesZone") &&
           line.param(QStringLiteral("Destination")).trimmed() == QLatin1String("Battlefield") &&
           line.has(QStringLiteral("OptionalDecider")) &&
           triggerEffectText(line, face).contains(QRegularExpression(QStringLiteral("\\bTriggered(New)?Card")));
}

void refreshOfferNames(Server_Game *game, GameEventStorage &ges)
{
    Server_Room *room = game->getRoom();
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    static const QRegularExpression oldLabel(QStringLiteral("^Trigger: (\\[[^\\]]*\\] )?"));
    for (Server_Player *owner : serverrules::livePlayers(game)) {
        const Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
        for (Server_Card *offer : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (!mergeableOffer(offer) || offer->getOfferedTrigger() == rules::kGrantedTriggerOffer) {
                continue;
            }
            const rules::CardFace *face = offerFaceOf(*library, offer);
            if (!face || offer->getOfferedTrigger() >= face->triggers.size() ||
                !triggerNamesEntered(face->triggers[offer->getOfferedTrigger()], *face)) {
                continue;
            }
            const QRegularExpressionMatch match = oldLabel.match(offer->getAnnotation());
            if (!match.hasMatch()) {
                continue; // the player wrote their own note
            }
            QString label;
            if (offer->getOfferCount() == 1) {
                label = QStringLiteral("[%1] ").arg(
                    enteredLabel(*library, offer->getOfferedEvent(),
                                 triggerEffectText(face->triggers[offer->getOfferedTrigger()], *face)));
            }
            const QString text = (QStringLiteral("Trigger: ") + label + offer->getAnnotation().mid(match.capturedEnd()))
                                     .left(MAX_TEXT_LENGTH);
            if (text != offer->getAnnotation()) {
                owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::STACK, offer->getId(), AttrAnnotation,
                                         text);
            }
        }
    }
}

int mergeOffers(Server_Player *owner,
                Server_Card *survivor,
                const rules::CardScriptLibrary &library,
                int memberLimit,
                GameEventStorage &ges,
                const std::function<bool(const Server_Card *)> &keepApart)
{
    Server_CardZone *stack = owner->getZones().value(ZoneNames::STACK);
    if (!stack || !mergeableOffer(survivor) || offerNeverMerges(library, survivor)) {
        return 0;
    }
    const bool pinned = offerNeedsSameWatcher(library, survivor);
    const auto sameTrigger = [&](const Server_Card *other) {
        if (!mergeableOffer(other) || other->getName() != survivor->getName() ||
            other->getProviderId() != survivor->getProviderId() ||
            other->getActiveFace() != survivor->getActiveFace() ||
            other->getOfferedTrigger() != survivor->getOfferedTrigger() ||
            other->getOfferedTriggerSvar() != survivor->getOfferedTriggerSvar()) {
            return false;
        }
        if ((pinned || offerNeedsSameWatcher(library, other)) &&
            other->getOfferedTriggerSource() != survivor->getOfferedTriggerSource()) {
            return false;
        }
        return !(keepApart && keepApart(other)); // asked last, so it only hears about offers of this group
    };
    // #2018: a merge never moves an offer past another stack object (CR 405.5). It walks the game-wide stack order
    // (every player's stack) out from the survivor and takes in only the unbroken run of offers of its own group on
    // either side: any other object (an opponent's spell, an activated ability, another trigger, an offer held apart or
    // one that would take the group past its limit) ends the run on that side.
    Server_Game *game = owner->getGame();
    if (!game) {
        return 0;
    }
    const QList<StackRef> &order = game->getStackOrder();
    const int at = int(order.indexOf(StackRef{owner->getPlayerId(), survivor->getId()}));
    if (at < 0) {
        return 0;
    }
    int total = survivor->getOfferCount();
    const auto joins = [&](const StackRef &ref) -> Server_Card * {
        if (ref.playerId != owner->getPlayerId()) {
            return nullptr;
        }
        Server_Card *other = stack->getCard(ref.cardId);
        if (!other || !sameTrigger(other) || total + other->getOfferCount() > memberLimit) {
            return nullptr;
        }
        total += other->getOfferCount();
        return other;
    };
    QList<Server_Card *> absorbed; // bottom to top
    for (int i = at - 1; i >= 0; --i) {
        Server_Card *other = joins(order[i]);
        if (!other) {
            break;
        }
        absorbed.prepend(other);
    }
    for (int i = at + 1; i < order.size(); ++i) {
        Server_Card *other = joins(order[i]);
        if (!other) {
            break;
        }
        absorbed.append(other);
    }
    for (Server_Card *other : absorbed) {
        survivor->absorbOfferedMembers(*other);
        removeOfferToken(owner, other, ges, false);
    }
    if (!absorbed.isEmpty()) {
        refreshOfferGroupText(owner, survivor, ges);
    }
    return int(absorbed.size());
}

bool tooManyUnchecked(int unchecked, int considered)
{
    return unchecked > 0 && unchecked * 4 > considered;
}

QString uncheckedLabel(const QString &name)
{
    return QStringLiteral("%1 (not checked)").arg(name);
}

QString uncheckedNote(int unchecked)
{
    if (unchecked <= 0) {
        return {};
    }
    return unchecked == 1
               ? QStringLiteral(
                     " (1 card the server can't check is listed as \"not checked\"; choose it only if it fits)")
               : QStringLiteral(
                     " (%1 cards the server can't check are listed as \"not checked\"; choose them only if they fit)")
                     .arg(unchecked);
}

Server_Card *createAbilityOffer(Server_AbstractPlayer *player,
                                Server_CardZone *stack,
                                const TokenCardRef &ref,
                                const QString &annotation,
                                const AbilityTokenMark &mark,
                                GameEventStorage &ges)
{
    return player->createTokenCard(stack, ref, stack->getCards().size(), 0, annotation, true, ges, false, QString(),
                                   QString(), mark);
}
} // namespace effectsupport
