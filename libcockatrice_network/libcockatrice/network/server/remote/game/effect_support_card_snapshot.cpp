// Card owners and lookups, card moves, and card snapshot / restore for undo, split out of effect_support.cpp (#4657).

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

using effecthandlers::findLivePlayer;
using effecthandlers::nameOf;

namespace effectsupport
{
/// The card's owner. A card that moved to another player's zone carries an "Owner: name" line in its
/// annotation (see Server_AbstractPlayer::onCardBeingMoved); otherwise the battlefield's player owns it.
/// Returns nullptr when the annotation names nobody in the game.
static Server_Player *ownerOf(Server_Game *game, const Server_Card *card, Server_Player *battlefield)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    const QRegularExpressionMatch match = ownerRegex.match(card->getAnnotation());
    if (!match.hasMatch()) {
        return battlefield;
    }
    const QString name = match.captured(1).trimmed();
    for (Server_AbstractPlayer *p : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(p);
        if (player && player->getUserInfo() &&
            QString::compare(QString::fromStdString(player->getUserInfo()->name()), name, Qt::CaseInsensitive) == 0) {
            return player;
        }
    }
    return nullptr;
}

Server_Player *cardOwner(Server_Game *game, const Server_Card *card, Server_Player *battlefield)
{
    return card && game ? ownerOf(game, card, battlefield) : battlefield;
}

/// Finds the owner of @p permanent on @p battlefield and checks that it can go to one of the owner's
/// zones. Returns the reason it can't, or an empty string.
QString findOwner(Server_Game *game, const Server_Card *permanent, Server_Player *battlefield, Server_Player *&owner)
{
    owner = ownerOf(game, permanent, battlefield);
    if (!owner) {
        return QStringLiteral("can't find the owner of %1 named in its annotation").arg(nameOf(permanent));
    }
    if (owner->getConceded()) {
        return QStringLiteral("the owner of %1 has left the game; remove it by hand").arg(nameOf(permanent));
    }
    // A stolen permanent that is attached or has attachments is left to the players.
    if (owner != battlefield && (permanent->getParentCard() || !permanent->getAttachedCards().isEmpty())) {
        return QStringLiteral("%1 is attached or has attachments; resolve it by hand").arg(nameOf(permanent));
    }
    return {};
}

Server_Card *cardInZone(const Server_CardZone *zone, int id)
{
    if (!zone || id < 0) {
        return nullptr;
    }
    for (Server_Card *card : zone->getCards()) {
        if (card && card->getId() == id) {
            return card;
        }
    }
    return nullptr;
}

QString cardOptionKey(const Server_Card *card)
{
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    return QStringLiteral("p%1c%2")
        .arg(zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1)
        .arg(card ? card->getId() : -1);
}

Server_Card *cardOfOptionKey(Server_Game *game, const QString &key, const QString &zoneName)
{
    const int split = key.indexOf(QLatin1Char('c'));
    if (!key.startsWith(QLatin1Char('p')) || split < 0) {
        return nullptr;
    }
    bool playerOk = false;
    bool cardOk = false;
    const int playerId = key.mid(1, split - 1).toInt(&playerOk);
    const int cardId = key.mid(split + 1).toInt(&cardOk);
    Server_Player *holder = playerOk && cardOk ? findLivePlayer(game, playerId) : nullptr;
    Server_CardZone *zone = holder ? holder->getZones().value(zoneName) : nullptr;
    return zone ? zone->getCard(cardId) : nullptr;
}

Response::ResponseCode moveCards(GameEventStorage &ges,
                                 Server_Player *mover,
                                 Server_CardZone *from,
                                 const QList<Server_Card *> &cards,
                                 Server_CardZone *to,
                                 int x,
                                 const QString &activeFace)
{
    QList<CardToMove *> moves;
    for (const Server_Card *card : cards) {
        auto *move = new CardToMove;
        move->set_card_id(card->getId());
        if (!activeFace.isEmpty()) {
            move->set_active_face(activeFace.toStdString());
        }
        moves.append(move);
    }
    // onto the battlefield the server picks each card's row from its types
    const bool toTable = to->getName() == QLatin1String(ZoneNames::TABLE);
    const Response::ResponseCode result = mutators::moveCard(
        mover, ges, from, QList<const CardToMove *>(moves.cbegin(), moves.cend()), to, x, toTable ? kAutoTableRow : 0);
    qDeleteAll(moves);
    return result;
}

Response::ResponseCode leaveBattlefield(GameEventStorage &ges,
                                        Server_Player *holder,
                                        Server_Player *owner,
                                        const QList<Server_Card *> &cards,
                                        const QString &destination,
                                        int x)
{
    const Server_AbstractPlayer::CrossOwnerMoves cross(owner);
    return moveCards(ges, owner, holder->getZones().value(ZoneNames::TABLE), cards,
                     owner->getZones().value(destination), x);
}

ResolveSnapshotCard
snapshotCard(const Server_Card *card, int controllerId, int ownerId, const QString &destinationZone, int destinationX)
{
    ResolveSnapshotCard snap;
    snap.playerId = controllerId;
    snap.ownerId = ownerId;
    snap.cardId = card->getId();
    snap.movedCardId = card->getId();
    snap.destinationZone = destinationZone;
    snap.destinationX = destinationX;
    snap.wasToken = card->getDestroyOnZoneChange();
    snap.tokenObject = snap.wasToken ? const_cast<Server_Card *>(card) : nullptr;
    snap.tokenSerial = snap.wasToken ? card->getSerial() : 0;
    if (card->isOfferedTrigger()) {
        snap.offeredTrigger = card->getOfferedTrigger();
        snap.offeredTriggerSvar = card->getOfferedTriggerSvar();
        snap.offeredEvent = card->getOfferedEvent();
        snap.spawnerEvent = card->getSpawnerEvent();
        snap.spawnerEventSet = card->hasSpawnerEvent();
        snap.offeredAbility = card->getOfferedAbility();
        snap.offeredCantCopy = card->getOfferedCantCopy();
        if (const Server_Card *source = card->getOfferedTriggerSource()) {
            snap.offeredTriggerSourceId = source->getId();
            if (source->getZone() && source->getZone()->getPlayer()) {
                snap.offeredTriggerSourcePlayerId = source->getZone()->getPlayer()->getPlayerId();
                if (source->getZone()->getName() != QLatin1String(ZoneNames::TABLE)) {
                    snap.offeredTriggerSourceZone = source->getZone()->getName();
                }
            }
        }
    }
    snap.rules = card->snapshotRules();
    // Internal undo snapshot: it restores the hidden face-down card itself, never shown as a public identity.
    const QString snapshotName = card->getName();
    snap.name = snapshotName;
    snap.activeFace = card->getActiveFace();
    snap.providerId = card->getProviderId();
    snap.x = card->getX();
    snap.y = card->getY();
    snap.faceDown = card->getFaceDown();
    snap.tapped = card->getTapped();
    snap.attacking = card->getAttacking();
    snap.doesntUntap = card->getDoesntUntap();
    snap.damage = card->getDamage();
    snap.summoningSick = card->getSummoningSick();
    snap.color = card->getColor();
    snap.pt = card->getPT();
    snap.basePT = card->getBasePT();
    snap.ptOverride = card->getPtOverride();
    snap.manualPowerDelta = card->getManualPowerDelta();
    snap.manualToughnessDelta = card->getManualToughnessDelta();
    snap.annotation = card->getAnnotation();
    snap.counters = card->getCounters();
    snap.counterTypes = card->getCounterTypes();
    snap.tokenScript = card->getTokenScript();
    snap.tokenTypes = card->getTokenTypes();
    if (Server_Card *parent = card->getParentCard()) {
        if (parent->getZone() && parent->getZone()->getPlayer()) {
            snap.attachPlayerId = parent->getZone()->getPlayer()->getPlayerId();
            snap.attachZone = parent->getZone()->getName();
            snap.attachCardId = parent->getId();
        }
    }
    const Server_CardZone *zone = card->getZone();
    if (zone && zone->getName() == QLatin1String(ZoneNames::TABLE) && zone->getPlayer()) {
        QList<ControlEffect> kept;
        for (const ControlEffect &entry : zone->getPlayer()->getGame()->getControlEffects()) {
            // An Aura's own control static is worked out again from the board.
            if (entry.kind != ControlEffect::Kind::StaticAura && entry.subject == card &&
                entry.subjectZoneChanges == card->getZoneChanges()) {
                kept.append(entry);
            }
        }
        if (!kept.isEmpty()) {
            snap.controlEffects = std::make_shared<const QList<ControlEffect>>(kept);
            snap.controlNextMoment = zone->getPlayer()->getGame()->controlNextMoment();
        }
        snap.combatPlace = combat::placeOf(zone->getPlayer()->getGame(), controllerId, card);
        snap.leftEffects = zone->getPlayer()->getGame()->effectsLeavingWith(card, controllerId);
    }
    return snap;
}

void restoreCardState(Server_Player *owner,
                      const QString &zoneName,
                      Server_Card *card,
                      const ResolveSnapshotCard &snap,
                      GameEventStorage &ges)
{
    if (!card) {
        return;
    }
    const int ownerId = owner->getPlayerId();
    const int cardId = card->getId();
    // KW-MUTATE: the leave this undo takes back split a merged permanent; the components still in that zone merge back.
    if (zoneName == ZoneNames::TABLE && card->departedMerge.hostChanges >= 0) {
        const Server_Card::DepartedMerge record = card->departedMerge;
        card->departedMerge = {};
        Server_AbstractPlayer *taker = owner->getGame() ? owner->getGame()->getPlayer(record.ownerId) : nullptr;
        Server_CardZone *zone = taker ? taker->getZones().value(record.zone) : nullptr;
        QList<Server_Card *> components;
        for (int id : record.newIds) {
            // A hidden zone (the library) reads getCard's argument as a position, so find the card by its id.
            Server_Card *component = nullptr;
            if (zone) {
                for (Server_Card *candidate : zone->getCards()) {
                    if (candidate->getId() == id) {
                        component = candidate;
                        break;
                    }
                }
            }
            if (!component) {
                components.clear();
                break;
            }
            components.append(component);
        }
        if (card->getZoneChanges() == record.hostChanges + 1 && !components.isEmpty() &&
            components.size() == record.newIds.size()) {
            for (int i = 0; i < components.size(); ++i) {
                Server_Card *component = components.at(i);
                zone->removeCard(component);
                Event_DestroyCard destroyed;
                destroyed.set_zone_name(zone->getName().toStdString());
                destroyed.set_card_id(static_cast<google::protobuf::uint32>(component->getId()));
                ges.enqueueGameEvent(destroyed, taker->getPlayerId());
                component->setId(record.oldIds.at(i));
                card->appendMergedCard(component);
            }
            card->setMergedTop(record.oldTop);
        }
    }
    // The whole rules state (monstrous, chosen type/colour/cards, imprinted cards, ETB flags...) except the fields
    // re-sent below as attribute events. Clients see the chosen/copy summary through the annotation re-sent below.
    card->restoreRules(snap.rules);
    if (zoneName == ZoneNames::TABLE) {
        // Entering the battlefield made the P/T the card was sent with its base; put the real base back.
        card->setBasePT(snap.basePT);
        card->setPtOverride(snap.ptOverride);
        card->setManualPtDelta(snap.manualPowerDelta, snap.manualToughnessDelta);
    }
    if (!snap.activeFace.isEmpty() && card->getActiveFace() != snap.activeFace) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrActiveFace, snap.activeFace);
        // setActiveFace restamps when the face changes on TABLE; restore the pre-leave timestamp.
        card->setTimestamp(snap.rules.timestamp);
    }
    if (snap.tapped && !card->getTapped()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrTapped, QStringLiteral("1"));
    }
    if (snap.attacking && !card->getAttacking()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrAttacking, QStringLiteral("1"));
    }
    if (snap.doesntUntap && !card->getDoesntUntap()) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrDoesntUntap, QStringLiteral("1"));
    }
    if (zoneName == ZoneNames::TABLE && card->getSummoningSick() != snap.summoningSick) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrSummoningSick,
                                 snap.summoningSick ? QStringLiteral("1") : QStringLiteral("0"));
    }
    if (snap.damage > 0 && card->getDamage() != snap.damage) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrDamage, QString::number(snap.damage));
    }
    if (!snap.annotation.isEmpty() && card->getAnnotation() != snap.annotation) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrAnnotation, snap.annotation);
    }
    if (!snap.pt.isEmpty() && card->getPT() != snap.pt) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrPT, snap.pt);
    }
    if (!snap.color.isEmpty() && card->getColor() != snap.color) {
        owner->setCardAttrHelper(ges, ownerId, zoneName, cardId, AttrColor, snap.color);
    }
    ResponseContainer rc(0);
    for (auto it = snap.counters.cbegin(); it != snap.counters.cend(); ++it) {
        if (it.value() == 0) {
            continue;
        }
        if (const QString type = snap.counterTypes.value(it.key()); !type.isEmpty()) {
            // Restore under the original id as well as the type, so ids stay stable across undo.
            Event_SetCardCounter event;
            event.set_zone_name(zoneName.toStdString());
            event.set_card_id(cardId);
            if (card->setCounterWithType(it.key(), type, it.value(), &event)) {
                ges.enqueueGameEvent(event, ownerId);
            }
            continue;
        }
        Command_SetCardCounter cmd;
        cmd.set_zone(zoneName.toStdString());
        cmd.set_card_id(cardId);
        cmd.set_counter_id(it.key());
        cmd.set_counter_value(it.value());
        owner->cmdSetCardCounter(cmd, rc, ges);
    }
}

void restoreMovedCardId(Server_Game *game, Server_Card *card, const Server_CardZone *origin, int fromId)
{
    if (!card || !origin || fromId < 0 || card->getZone() != origin || card->getId() == fromId) {
        return;
    }
    const int movedId = card->getId();
    card->setId(fromId);
    if (game) {
        if (origin->getName() == QLatin1String(ZoneNames::STACK) && origin->getPlayer()) {
            game->renameStackCard(origin->getPlayer()->getPlayerId(), movedId, fromId);
        }
        game->markRewindResync();
    }
}

Server_Card *
recreateToken(Server_Player *owner, const QString &zoneName, const ResolveSnapshotCard &snap, GameEventStorage &ges)
{
    Server_CardZone *zone = owner->getZones().value(zoneName);
    if (!zone) {
        return nullptr;
    }
    QSet<int> beforeIds;
    for (const Server_Card *c : zone->getCards()) {
        beforeIds.insert(c->getId());
    }
    Command_CreateToken cmd;
    cmd.set_zone(zoneName.toStdString());
    cmd.set_card_name(snap.name.toStdString());
    cmd.set_card_provider_id(snap.providerId.toStdString());
    cmd.set_color(snap.color.toStdString());
    cmd.set_pt((snap.basePT.isEmpty() ? snap.pt : snap.basePT).toStdString());
    cmd.set_annotation(snap.annotation.toStdString());
    cmd.set_destroy_on_zone_change(true);
    cmd.set_face_down(snap.faceDown);
    cmd.set_x(snap.x);
    cmd.set_y(snap.y);
    // An ability token on the stack comes back marked before its create event goes out.
    Server_Card *markSource = nullptr;
    if (snap.offeredTrigger >= 0 || snap.offeredAbility >= 0) {
        if (Server_Player *sourceController = findLivePlayer(owner->getGame(), snap.offeredTriggerSourcePlayerId)) {
            const QString sourceZone = snap.offeredTriggerSourceZone.isEmpty() ? QString::fromLatin1(ZoneNames::TABLE)
                                                                               : snap.offeredTriggerSourceZone;
            if (Server_CardZone *table = sourceController->getZones().value(sourceZone)) {
                markSource = table->getCard(snap.offeredTriggerSourceId);
            }
        }
        // With the source as it was then, so the create event doesn't take a later face-down card for the same one.
        owner->setNextTokenMark(AbilityTokenMark{markSource, snap.offeredAbility >= 0 ? snap.offeredAbility : -1,
                                                 snap.offeredAbility >= 0 ? -1 : snap.offeredTrigger, nullptr,
                                                 snap.rules.offeredSourceZoneChanges, snap.rules.offeredSourceSerial});
    }
    ResponseContainer rc(0);
    // Back under the id and on the slot it had.
    owner->setNextTokenId(snap.cardId);
    Server_CardZone::ExactPlacementScope exact(zone);
    const Response::ResponseCode created = owner->cmdCreateToken(cmd, rc, ges);
    owner->setNextTokenId(-1);
    owner->setNextTokenMark(AbilityTokenMark());
    if (created != Response::RespOk) {
        return nullptr;
    }
    for (Server_Card *c : zone->getCards()) {
        if (!beforeIds.contains(c->getId())) {
            // Undo brings the same game object back: the new Server_Card takes over the old object's serial.
            c->adoptSerial(snap.tokenSerial);
            c->setTokenScript(snap.tokenScript);
            c->setTokenTypes(snap.tokenTypes);
            c->restoreRules(snap.rules);
            if (snap.offeredTrigger >= 0 || snap.offeredAbility >= 0) {
                c->setOfferedCantCopy(snap.offeredCantCopy);
                Server_Card *source = markSource;
                if (snap.offeredAbility >= 0) {
                    c->setOfferedAbility(snap.offeredAbility, source, true);
                    // A granted ability keeps the line it runs (grantedAbilityLineOf) in the svar slot.
                    c->setOfferedTriggerSvar(snap.offeredTriggerSvar);
                } else {
                    c->setOfferedTrigger(snap.offeredTrigger, source, true);
                    c->setOfferedTriggerSvar(snap.offeredTriggerSvar);
                    c->setOfferedEvent(snap.offeredEvent);
                    if (snap.spawnerEventSet) {
                        c->setSpawnerEvent(snap.spawnerEvent);
                    }
                }
            }
            return c;
        }
    }
    return nullptr;
}

/// Forge's name for one of our zones, for matching `Origin$` / `Destination$`.
void imprintMadeTokens(Server_Card *source, const QList<Server_Card *> &tokens, ResolveUndoStep &undoStep)
{
    if (!source || tokens.isEmpty() || !source->getZone() ||
        source->getZone()->getName() != QLatin1String(ZoneNames::TABLE) || !source->getZone()->getPlayer()) {
        return;
    }
    const QList<Server_Card *> earlier = source->getImprintedCards();
    QList<Server_Card *> imprinted = earlier;
    QVariantList imprintedIds;
    for (Server_Card *token : tokens) {
        if (token && !imprinted.contains(token)) {
            imprinted.append(token);
            imprintedIds.append(token->getId());
        }
    }
    if (imprintedIds.isEmpty()) {
        return;
    }
    QVariantList earlierPlayerIds;
    QVariantList earlierCardIds;
    for (Server_Card *each : earlier) {
        if (each->getZone() && each->getZone()->getPlayer()) {
            earlierPlayerIds.append(each->getZone()->getPlayer()->getPlayerId());
            earlierCardIds.append(each->getId());
        }
    }
    source->setImprintedCards(imprinted);
    undoStep.data.insert(QStringLiteral("imprintEarlierPlayerIds"), earlierPlayerIds);
    undoStep.data.insert(QStringLiteral("imprintEarlierCardIds"), earlierCardIds);
    undoStep.data.insert(QStringLiteral("imprintSourcePlayerId"), source->getZone()->getPlayer()->getPlayerId());
    undoStep.data.insert(QStringLiteral("imprintSourceId"), source->getId());
    undoStep.data.insert(QStringLiteral("imprintTokenIds"), imprintedIds);
}

QString forgeZone(const QString &zone)
{
    return rules::forgeWordOf(zone);
}
} // namespace effectsupport
