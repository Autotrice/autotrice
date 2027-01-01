#include "server_abstract_player.h"

#include "../server.h"
#include "../server_room.h"
#include "copy_origin.h"
#include "dump_zone_range.h"
#include "effect_handler.h"
#include "effect_support_card_snapshot.h"
#include "effect_support_move_verdict.h"
#include "effect_support_offer_lifecycle.h"
#include "effect_support_token_planner.h"
#include "effect_support_untap_face_up.h"
#include "effects/replacement_body.h"
#include "game/server_abstract_participant.h"
#include "game/server_arrowtarget.h"
#include "game/server_combat.h"
#include "game_state_snapshot.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/color.pb.h"
#include "libcockatrice/protocol/pb/command_set_card_printing.pb.h"
#include "libcockatrice/protocol/pb/command_set_freeform_battlefield.pb.h"
#include "libcockatrice/protocol/pb/event_set_card_printing.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_arrow.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_card.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_cardcounter.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_zone.pb.h"
#include "libcockatrice/utility/card_ref.h"
#include "libcockatrice/utility/playmat_params.h"
#include "server_arrow.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_enter_copy.h"
#include "server_enter_event.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_grid_grouping.h"
#include "server_keyword_statics.h"
#include "server_lost_abilities.h"
#include "server_move_card_struct.h"
#include "server_mutators.h"
#include "server_phasing.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_support.h"
#include "undo_entries.h"

#include <QHash>
#include <QList>
#include <QListIterator>
#include <QMapIterator>
#include <QObject>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSharedPointer>
#include <QVariant>
#include <algorithm>
#include <google/protobuf/stubs/port.h>
#include <iterator>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/command_roll_die.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_shuffle.pb.h>
#include <libcockatrice/protocol/pb/context_concede.pb.h>
#include <libcockatrice/protocol/pb/context_move_card.pb.h>
#include <libcockatrice/protocol/pb/context_ready_start.pb.h>
#include <libcockatrice/protocol/pb/context_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/event_attach_card.pb.h>
#include <libcockatrice/protocol/pb/event_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/event_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_create_token.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_destroy_card.pb.h>
#include <libcockatrice/protocol/pb/event_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/token_effect.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/utility/dice_limits.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <ranges>
#include <set>
#include <string>

class Server_AbstractUserInterface;

Server_AbstractPlayer::Server_AbstractPlayer(Server_Game *_game,
                                             int _playerId,
                                             const ServerInfo_User &_userInfo,
                                             bool _judge,
                                             Server_AbstractUserInterface *_userInterface)
    : Server_AbstractParticipant(_game, _playerId, _userInfo, {.isJudge = _judge}, _userInterface), conceded(false),
      deck(nullptr), sideboardLocked(true), readyStart(false), nextCardId(0)
{
}

Server_AbstractPlayer::~Server_AbstractPlayer() = default;

int Server_AbstractPlayer::getCardCount() const
{
    int result = 0;
    for (auto *zone : zones) {
        result += zone->getCards().size();
    }
    return result;
}

void Server_AbstractPlayer::prepareDestroy()
{
    delete deck;
    deck = nullptr;

    removeFromGame();
    clearZones();

    deleteLater();
}

int Server_AbstractPlayer::newCardId()
{
    return nextCardId++;
}

void Server_AbstractPlayer::setupZones()
{
    nextCardId = 0;
}

void Server_AbstractPlayer::clearZones()
{
    for (Server_CardZone *zone : zones) {
        delete zone;
    }
    zones.clear();

    for (Server_Arrow *arrow : arrows) {
        delete arrow;
    }
    arrows.clear();
}

void Server_AbstractPlayer::addZone(Server_CardZone *zone)
{
    zones.insert(zone->getName(), zone);
}

void Server_AbstractPlayer::addArrow(Server_Arrow *arrow)
{
    arrows.insert(arrow->getId(), arrow);
}

void Server_AbstractPlayer::updateArrowId(int id)
{
    auto *arrow = arrows.take(id);
    arrows.insert(arrow->getId(), arrow);
}

Server_Arrow *Server_AbstractPlayer::takeArrow(int arrowId)
{
    return arrows.take(arrowId);
}

bool Server_AbstractPlayer::deleteArrow(int arrowId)
{
    Server_Arrow *arrow = arrows.value(arrowId, 0);
    if (!arrow) {
        return false;
    }
    arrows.remove(arrowId);
    delete arrow;
    return true;
}

/**
 * Creates the create token event.
 * By default, will set event's name and color fields to empty if the token is face-down, and leaves out the source of
 * an ability when that isn't public (Server_Card::isOfferedSourcePublic)
 */
static Event_CreateToken makeCreateTokenEvent(Server_CardZone *zone,
                                              Server_Card *card,
                                              int xCoord,
                                              int yCoord,
                                              bool revealFacedownInfo = false,
                                              bool knowsAbilitySource = false)
{
    Event_CreateToken event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    event.set_face_down(card->getFaceDown());

    if (!card->getFaceDown()) {
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
        event.set_card_provider_id(card->getProviderId().toStdString());
    } else if (revealFacedownInfo) {
        event.set_card_name(card->getName().toStdString()); // hidden-name: reveal to the owner's own view
        event.set_card_provider_id(card->getProviderId().toStdString());
    }

    event.set_color(card->getColor().toStdString());
    event.set_pt(card->getPT().toStdString());
    event.set_annotation(card->getAnnotation().toStdString());
    if (!card->getFaceDown() && !card->getTokenScript().isEmpty()) {
        event.set_token_script(card->getTokenScript().toStdString());
        if (!card->getTokenTypes().isEmpty()) {
            event.set_types(card->getTokenTypes().toStdString());
        }
    }
    event.set_destroy_on_zone_change(card->getDestroyOnZoneChange());
    if (card->isOfferedTrigger()) {
        event.set_ability_token(true);
        if (const Server_Card *source = card->getOfferedTriggerSource();
            source && (knowsAbilitySource || card->isOfferedSourcePublic())) {
            event.set_ability_source_id(source->getId());
        }
        if (card->isOfferedAbility()) {
            event.set_ability_index(card->getOfferedAbility());
        }
    }
    event.set_x(xCoord);
    event.set_y(yCoord);
    return event;
}

static Event_AttachCard makeAttachCardEvent(Server_Card *attachedCard, Server_Card *parentCard = nullptr)
{
    Event_AttachCard event;
    event.set_start_zone(attachedCard->getZone()->getName().toStdString());
    event.set_card_id(attachedCard->getId());

    if (parentCard) {
        event.set_target_player_id(parentCard->getZone()->getPlayer()->getPlayerId());
        event.set_target_zone(parentCard->getZone()->getName().toStdString());
        event.set_target_card_id(parentCard->getId());
    }

    return event;
}

/**
 * Determines whether moving the card from startZone to targetZone should cause the card to be destroyed.
 */
static bool
shouldDestroyOnMove(const Server_Card *card, const Server_CardZone *startZone, const Server_CardZone *targetZone)
{
    if (!card->getDestroyOnZoneChange()) {
        return false;
    }

    if (startZone->getName() == targetZone->getName()) {
        return false;
    }

    // An offered trigger is only a prompt, so it must never reach the battlefield as a permanent.
    if (card->isOfferedTrigger()) {
        return true;
    }

    // Allow tokens on the stack
    if ((startZone->getName() == ZoneNames::TABLE || startZone->getName() == ZoneNames::STACK) &&
        (targetZone->getName() == ZoneNames::TABLE || targetZone->getName() == ZoneNames::STACK)) {
        return false;
    }

    return true;
}

/**
 * @brief Determines whether the moved card should be face-down
 */
static bool
shouldBeFaceDown(const MoveCardStruct &cardStruct, const Server_CardZone *startZone, const Server_CardZone *targetZone)
{
    if (!targetZone) {
        return false;
    }

    // being face-down only makes sense for public zones
    if (targetZone->getType() != ServerInfo_Zone::PublicZone) {
        return false;
    }

    // face-down property in proto takes precedence
    if (cardStruct.cardToMove->has_face_down()) {
        return cardStruct.cardToMove->face_down();
    }

    // Default to keep face-down the same if zone didn't change.
    // Compare using zone names because face-down is maintained when changing controllers.
    if (startZone && startZone->getName() == targetZone->getName()) {
        return cardStruct.card->getFaceDown();
    }

    return false;
}

// FULLY-UNLOCK (CR 709.5i): unlocks the door a Room shows (Server_Game::noteDoorUnlocked) and, when that takes it from
// fewer than two unlocked doors to two, notes the Room as fully unlocked. Server_Game's noteEntered path unlocks only a
// first door (a Room enters showing the one half it was cast as), so it never fully unlocks at once.
static void unlockDoorAndNoteFully(Server_Game *game, Server_Card *card)
{
    const int before = card ? card->getUnlockedDoors().size() : 0;
    game->noteDoorUnlocked(card);
    if (card && before < 2 && card->getUnlockedDoors().size() >= 2) {
        game->noteCardEvent(rules::TriggerSpec::Event::FullyUnlock, card);
    }
}

/**
 * @brief Determines whether a set of moved cards is from the bottom of the deck
 */
static bool shouldBeFromTheBottom(const Server_CardZone *startZone, const std::set<MoveCardStruct> &cardsToMove)
{
    if (!startZone) {
        return false;
    }

    if (startZone->getName() != ZoneNames::DECK) {
        return false;
    }

    int movedCount = static_cast<int>(cardsToMove.size());
    int tailStart = startZone->getCards().size() - movedCount;
    if (tailStart <= 0) { // if the entire deck is moved it should not be considered from the bottom
        return false;
    }

    // check if the move is a contiguous block at the end of the deck, fail fast when not
    int expectedPosition = tailStart;
    for (const auto &card : cardsToMove) {
        if (card.position != expectedPosition) {
            return false;
        }
        ++expectedPosition;
    }

    return true;
}

/**
 * @brief Whether the attachment rules forbid moving this card to the given target.
 *
 * A card attached to a host on the table must move together with that host, and a card that
 * itself has attachments must not be stacked onto another card.
 */
/// The grid row an automated move (y == kAutoTableRow) puts @p card in on the battlefield: by its types, the way the
/// client does for a card it plays. A y the caller chose is kept.
static int resolveTableRow(Server_Game *game, const Server_Card *card, const Server_CardZone *targetZone, int yCoord)
{
    if (yCoord != kAutoTableRow) {
        return yCoord;
    }
    if (!targetZone->hasCoords()) {
        return 0;
    }
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (library) {
        const rules::CardFacts facts = serverrules::factsOf(*library, card, true);
        if (facts.typesKnown || !facts.types.isEmpty()) {
            return rules::tableGridRow(facts.types);
        }
    }
    return card->getPT().isEmpty() ? 1 : 0;
}

namespace serverrules
{
bool changeController(Server_Game *game,
                      Server_Card *card,
                      Server_Player *to,
                      GameEventStorage &ges,
                      bool allowAttached = true);
} // namespace serverrules

namespace
{
struct PreservedArrow
{
    Server_AbstractPlayer *player = nullptr;
    Server_Arrow *arrow = nullptr;
};

/// Collects all arrows incident to @p card and emits Event_DeleteArrow before Event_MoveCard without removing
/// the server-side arrows or incrementing vanishedTargets.
QList<PreservedArrow>
collectAndDeleteArrowsBeforeMove(Server_Game *game, const Server_Card *card, GameEventStorage &ges)
{
    QList<PreservedArrow> preserved;
    for (Server_AbstractPlayer *player : game->getPlayers().values()) {
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card || arrow->getTargetItem() == card) {
                preserved.append({player, arrow});
                Event_DeleteArrow event;
                event.set_arrow_id(arrow->getId());
                ges.enqueueGameEvent(event, player->getPlayerId());
            }
        }
    }
    return preserved;
}

/// Re-emits Event_CreateArrow after Event_MoveCard for arrows preserved across a controller change.
void emitPreservedArrows(GameEventStorage &ges, const QList<PreservedArrow> &preserved)
{
    for (const PreservedArrow &pa : preserved) {
        Event_CreateArrow event;
        pa.arrow->getInfo(event.mutable_arrow_info());
        ges.enqueueGameEvent(event, pa.player->getPlayerId());
    }
}

/// Emits Event_AttachCard natively after Event_MoveCard when an attached card moves to another table.
void emitNativeAttachIfAttached(GameEventStorage &ges, Server_Card *card, const Server_CardZone *targetzone)
{
    if (Server_Card *parent = card->getParentCard()) {
        if (parent->getZone() && parent->getZone()->getPlayer()) {
            ges.enqueueGameEvent(makeAttachCardEvent(card, parent), targetzone->getPlayer()->getPlayerId());
        }
    }
}

/// Mode$ Attached: notes that @p attachment became attached to @p host, with both sides' facts as they are now.
/// cmdAttachCard is the one path every attach takes (a manual attach, an Attach or Equip resolve, a card or token
/// entering attached), so one note covers them all.
void noteAttachedEvent(Server_Game *game, Server_Card *attachment, Server_Card *host)
{
    if (!game || !attachment || !host || !game->getAutomateCardEffects()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Attached;
    event.subject = attachment;
    event.subjectZoneChanges = attachment->getZoneChanges();
    serverrules::applyPublicIdentity(event, attachment);
    Server_CardZone *attachmentZone = attachment->getZone();
    Server_CardZone *hostZone = host->getZone();
    event.controllerId =
        attachmentZone && attachmentZone->getPlayer() ? attachmentZone->getPlayer()->getPlayerId() : -1;
    event.attachedTo = host;
    event.attachedToZoneChanges = host->getZoneChanges();
    event.attachedToControllerId = hostZone && hostZone->getPlayer() ? hostZone->getPlayer()->getPlayerId() : -1;
    event.turnPlayerId = game->turn().getActivePlayer();
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (library) {
        event.facts = serverrules::factsOf(*library, attachment, true, true);
        event.attachedToFacts = serverrules::factsOf(*library, host, false);
    }
    game->noteTriggerEvent(event);
}

/// Updates EndOfTurnBuffs pointing at @p fromPlayerId / @p oldCardId to @p toPlayerId / @p newCardId
/// across a battlefield control change without pruning buffs or recording departedTriggerBuffs.
void syncEotBuffsOnControlChange(Server_Game *game, int fromPlayerId, int oldCardId, int toPlayerId, int newCardId)
{
    if (!game || (fromPlayerId == toPlayerId && oldCardId == newCardId)) {
        return;
    }
    QList<EndOfTurnBuff> toRemove;
    QList<EndOfTurnBuff> toAdd;
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        const bool matchTarget = buff.targetPlayerId == fromPlayerId && buff.targetCardId == oldCardId;
        const bool matchAttacker =
            buff.mustBlockAttackerPlayerId == fromPlayerId && buff.mustBlockAttackerCardId == oldCardId;
        if (!matchTarget && !matchAttacker) {
            continue;
        }
        toRemove.append(buff);
        EndOfTurnBuff updated = buff;
        if (matchTarget) {
            if (updated.recordedCardId < 0 && !updated.duration.card) {
                updated.recordedPlayerId = fromPlayerId;
                updated.recordedCardId = oldCardId;
            }
            updated.targetPlayerId = toPlayerId;
            updated.targetCardId = newCardId;
        }
        if (matchAttacker) {
            if (updated.recordedAttackerCardId < 0) {
                updated.recordedAttackerPlayerId = fromPlayerId;
                updated.recordedAttackerCardId = oldCardId;
            }
            updated.mustBlockAttackerPlayerId = toPlayerId;
            updated.mustBlockAttackerCardId = newCardId;
        }
        toAdd.append(updated);
    }
    if (!toRemove.isEmpty()) {
        game->buffs().removeEotBuffs(toRemove);
        game->buffs().addEotBuffs(toAdd);
    }
}

/// The player an "Owner: name" line of @p annotation names, or nothing.
static QString ownerNameIn(const QString &annotation)
{
    static const QRegularExpression ownerRegex{QStringLiteral("Owner: ?([^\n]+)")};
    return ownerRegex.match(annotation).captured(1).trimmed();
}

/// @p annotation without any "Owner: name" line, keeping the other lines. The note is added as the first line with a
/// blank line after it; removing it drops that separator too.
static QString annotationWithoutOwner(const QString &annotation)
{
    if (!annotation.contains(QLatin1String("Owner:"))) {
        return annotation;
    }
    static const QRegularExpression ownerLineRegex{QStringLiteral("^[ \\t]*Owner: ?[^\\n]*(?:\\n{1,2})?"),
                                                   QRegularExpression::MultilineOption};
    QString cleaned = annotation;
    cleaned.remove(ownerLineRegex);
    while (cleaned.startsWith(QLatin1Char('\n'))) {
        cleaned.remove(0, 1);
    }
    while (cleaned.endsWith(QLatin1Char('\n'))) {
        cleaned.chop(1);
    }
    return cleaned;
}

/// Whether no card in any of @p player's zones currently uses id @p cardId.
static bool cardIdIsFree(const Server_AbstractPlayer *player, int cardId)
{
    if (!player || cardId < 0) {
        return false;
    }
    for (const Server_CardZone *zone : player->getZones()) {
        for (const Server_Card *each : zone->getCards()) {
            if (each && each->getId() == cardId) {
                return false;
            }
        }
    }
    return true;
}

/// The id @p card had while @p to controlled it, when that id is free there now; -1 otherwise.
static int rememberedCardIdFor(const Server_Card *card, const Server_AbstractPlayer *to)
{
    const int previous = card->previousCardIdOf(to->getPlayerId());
    return previous >= 0 && cardIdIsFree(to, previous) ? previous : -1;
}

void noteOwnerAnnotation(GameEventStorage &ges,
                         Server_Card *card,
                         const QString &recordedOwner,
                         const Server_CardZone *startzone,
                         const Server_CardZone *targetzone)
{
    const QString priorAnnotation = card->getAnnotation();
    const auto nameOf = [](const Server_CardZone *zone) {
        return QString::fromStdString(zone->getPlayer()->getUserInfo()->name());
    };
    const bool otherPlayer = startzone->getPlayer() != targetzone->getPlayer();
    const QString namedOwner = recordedOwner.isEmpty() ? ownerNameIn(priorAnnotation) : recordedOwner;
    const QString owner = namedOwner.isEmpty() && otherPlayer ? nameOf(startzone) : namedOwner;
    if (!owner.isEmpty() && owner == nameOf(targetzone)) {
        // Back with its owner: an "Owner:" note is stale and only gets in the way.
        const QString cleaned = annotationWithoutOwner(priorAnnotation);
        if (cleaned != priorAnnotation) {
            targetzone->getPlayer()->setCardAttrHelper(ges, targetzone->getPlayer()->getPlayerId(),
                                                       targetzone->getName(), card->getId(), AttrAnnotation, cleaned,
                                                       card);
        }
        return;
    }
    if (!otherPlayer || priorAnnotation.contains(QLatin1String("Owner:")) || owner.isEmpty()) {
        return;
    }
    const QString ownerAnnotation = QStringLiteral("Owner: ") + owner;
    targetzone->getPlayer()->setCardAttrHelper(
        ges, targetzone->getPlayer()->getPlayerId(), targetzone->getName(), card->getId(), AttrAnnotation,
        priorAnnotation.isEmpty() ? ownerAnnotation : ownerAnnotation + QStringLiteral("\n\n") + priorAnnotation, card);
}

void enqueueMoveCardEvents(GameEventStorage &ges,
                           int actorPlayerId,
                           const Server_CardZone *startzone,
                           const Server_CardZone *targetzone,
                           Server_Card *card,
                           int oldCardId,
                           int position,
                           bool sourceBeingLookedAt,
                           bool sourceKnownToPlayer,
                           bool targetHiddenToOthers,
                           bool sourceHiddenToOthers,
                           int newX,
                           int yCoord,
                           bool faceDown)
{
    Event_MoveCard eventOthers;
    eventOthers.set_start_player_id(startzone->getPlayer()->getPlayerId());
    eventOthers.set_start_zone(startzone->getName().toStdString());
    eventOthers.set_target_player_id(targetzone->getPlayer()->getPlayerId());
    if (startzone != targetzone) {
        eventOthers.set_target_zone(targetzone->getName().toStdString());
    }
    eventOthers.set_y(yCoord);
    eventOthers.set_face_down(faceDown);
    if (card->hasFreePosition()) {
        eventOthers.set_free_x(card->getFreeX());
        eventOthers.set_free_y(card->getFreeY());
    }

    Event_MoveCard eventPrivate(eventOthers);
    if (sourceBeingLookedAt || targetzone->getType() != ServerInfo_Zone::HiddenZone ||
        startzone->getType() != ServerInfo_Zone::HiddenZone) {
        eventPrivate.set_card_id(oldCardId);
        eventPrivate.set_new_card_id(card->getId());
    } else {
        eventPrivate.set_card_id(-1);
        eventPrivate.set_new_card_id(-1);
    }
    if (sourceKnownToPlayer || !(faceDown || targetzone->getType() == ServerInfo_Zone::HiddenZone)) {
        QString privateCardName = card->getName();
        eventPrivate.set_card_name(privateCardName.toStdString());
        eventPrivate.set_new_card_provider_id(card->getProviderId().toStdString());
        if (!card->getFoil().isEmpty()) {
            eventPrivate.set_new_card_foil(card->getFoil().toStdString());
        }
    }
    if (startzone->getType() == ServerInfo_Zone::HiddenZone) {
        eventPrivate.set_position(position);
    } else {
        eventPrivate.set_position(-1);
    }

    eventPrivate.set_x(newX);

    if ((startzone->getType() != ServerInfo_Zone::PublicZone) &&
        (startzone->getType() != ServerInfo_Zone::PrivateZone)) {
        eventOthers.set_position(position);
    }
    if (targetzone->getType() != ServerInfo_Zone::PrivateZone) {
        eventOthers.set_x(newX);
    }

    if ((startzone->getType() == ServerInfo_Zone::PublicZone) ||
        (targetzone->getType() == ServerInfo_Zone::PublicZone)) {
        eventOthers.set_card_id(oldCardId);
        if (!(sourceHiddenToOthers && targetHiddenToOthers)) {
            QString publicCardName = card->getName();
            eventOthers.set_card_name(publicCardName.toStdString());
            eventOthers.set_new_card_provider_id(card->getProviderId().toStdString());
            if (!card->getFoil().isEmpty()) {
                eventOthers.set_new_card_foil(card->getFoil().toStdString());
            }
        }
        eventOthers.set_new_card_id(card->getId());
    }

    ges.enqueueGameEvent(eventPrivate, actorPlayerId, GameEventStorageItem::SendToPrivate, actorPlayerId);
    ges.enqueueGameEvent(eventOthers, actorPlayerId, GameEventStorageItem::SendToOthers);
}
} // namespace

static bool violatesAttachmentRules(const Server_Card *card,
                                    const Server_CardZone *startZone,
                                    const Server_CardZone *targetZone,
                                    int xCoord,
                                    int yCoord)
{
    // Control changes between battlefields preserve attachments natively.
    if (startZone && startZone != targetZone && startZone->getName() == ZoneNames::TABLE &&
        targetZone->getName() == ZoneNames::TABLE) {
        return false;
    }

    // do not allow attached cards to move around on the table
    if (card->getParentCard() && targetZone->getName() == ZoneNames::TABLE) {
        return true;
    }

    // do not allow cards with attachments to stack with other cards
    return !card->getAttachedCards().isEmpty() && !targetZone->isColumnEmpty(xCoord, yCoord);
}

/**
 * @brief The ChangesZoneAll event for cards about to move together, or an event of kind None when there is none.
 *
 * Read before the move, so each card is as it was. Moves inside one zone name (reordering, a change of controller on
 * the battlefield) are not zone changes. A move that neither zone shows to everyone, or of a face-down card, keeps
 * only who moved it and where: what the cards are would show through an offer.
 */
struct PreMoveLki
{
    bool hasDiesFacts = false;
    rules::CardFacts diesFacts;
    CopyOriginPtr copyOrigin; ///< what the permanent can be copied as (CR 608.2h)
    bool hasZoneFacts = false;
    rules::CardFacts zoneFacts;
    bool hasAbilityLoss = false;
    bool abilitiesLost = false;
    bool abilitiesLossUnknown = false;
    QList<DepartedGrant> grants; ///< AddTrigger$ lines statics gave the card on the battlefield (it is judged after)
};

/// COUNTERS-REMAIN: the card's own line says its counters stay through a zone change. Read before the card leaves its
/// zone and before its per-card state is reset: a copy has the copied face's line (CR 707.2), a face-down permanent has
/// no abilities (CR 708.2a) and a permanent that lost its abilities has none either (CR 613.1f).
/// Ability loss of a card leaving the battlefield is read from the batch's pre-move snapshot (@p lki), so a permanent
/// that takes the loss with it (Humility) leaving in the same batch cannot change the answer by moving first.
static bool countersRemainOnLeaving(Server_Game *game,
                                    const Server_CardZone *startzone,
                                    const Server_Card *card,
                                    const PreMoveLki *lki)
{
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library || !game->getAutomateCardEffects() || card->getCounters().isEmpty() || card->getFaceDown()) {
        return false;
    }
    if (startzone->getName() == ZoneNames::TABLE) {
        if (lki && lki->hasAbilityLoss) {
            if (lki->abilitiesLost || lki->abilitiesLossUnknown) {
                return false;
            }
        } else if (abilityLossOf(game, *library, card).kind != AbilityLossKind::None) {
            return false;
        }
    }
    const rules::CardFace *printed = serverrules::printedFaceOf(*library, card);
    for (int i = 0; printed && i < printed->statics.size(); ++i) {
        if (rules::countersRemainStatic(printed->statics.at(i))) {
            return true;
        }
    }
    return false;
}

static TriggerEvent zoneBatchBefore(Server_Game *game,
                                    const Server_CardZone *startzone,
                                    const Server_CardZone *targetzone,
                                    const std::set<MoveCardStruct> &cardsToMove,
                                    QHash<const Server_Card *, PreMoveLki> *preMoveLkiOut = nullptr)
{
    TriggerEvent event;
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!game->getAutomateCardEffects() || !library || startzone->getName() == targetzone->getName()) {
        return event;
    }
    const bool fromTable = startzone->getName() == ZoneNames::TABLE;
    const bool toTable = targetzone->getName() == ZoneNames::TABLE;
    const bool shown =
        startzone->getType() == ServerInfo_Zone::PublicZone || targetzone->getType() == ServerInfo_Zone::PublicZone;
    const int startId = startzone->getPlayer()->getPlayerId();
    const int targetId = targetzone->getPlayer()->getPlayerId();
    // Single BoardEvalScope for the entire pre-move LKI snapshot (before any card leaves startzone): avoids O(M * N^2)
    // board rebuilds during bulk token wipes / UndoResolve and matches CR 603.10a simultaneous LKI semantics.
    serverrules::BoardEvalScope evalScope(game, *library);
    for (const MoveCardStruct &entry : cardsToMove) {
        const Server_Card *card = entry.card;
        if (card->isOfferedTrigger()) {
            continue;
        }
        ZoneBatchCard moved;
        moved.card = entry.card;
        moved.cardKey = entry.card->getSerial();
        moved.zoneChanges = card->getZoneChanges();
        serverrules::applyPublicIdentity(moved, card, entry.cardToMove && entry.cardToMove->face_down());
        moved.leftBattlefield = fromTable && !moved.faceDown;
        PreMoveLki lki;
        if (shown && !moved.faceDown) {
            moved.facts = serverrules::factsOf(*library, card, false);
            lki.hasZoneFacts = true;
            lki.zoneFacts = moved.facts;
        }
        if (fromTable) {
            const AbilityLoss loss = abilityLossOf(game, *library, card);
            lki.hasAbilityLoss = true;
            lki.abilitiesLost = (loss.kind == AbilityLossKind::Lost);
            lki.abilitiesLossUnknown = (loss.kind == AbilityLossKind::Unknown);
            if (moved.leftBattlefield) {
                moved.abilitiesLost = lki.abilitiesLost;
                moved.abilitiesLossUnknown = lki.abilitiesLossUnknown;
            }
            if (!toTable) {
                lki.hasDiesFacts = true;
                lki.diesFacts = serverrules::factsOf(*library, card, true, true);
                lki.copyOrigin = effecthandlers::recordCopyOrigin(*library, card);
                if (!lki.abilitiesLost && !lki.abilitiesLossUnknown) {
                    for (const GrantedTriggerSet::Line &grant : grantedTriggersOf(game, *library, card).lines) {
                        if (!grant.gained && grant.grantor && grant.face) {
                            lki.grants.append({QPointer<QObject>(const_cast<Server_Card *>(grant.grantor)), grant.face,
                                               grant.svars, grant.hostPlayers, grant.hostPlayersKnown});
                        }
                    }
                }
            }
        }
        if (preMoveLkiOut) {
            preMoveLkiOut->insert(card, lki);
        }
        // A card goes to its owner's zone; the battlefield it stood on or reached says who controls it.
        moved.ownerId = !toTable ? targetId : (!fromTable ? startId : -1);
        moved.controllerId = fromTable ? startId : (toTable ? targetId : moved.ownerId);
        event.batch.append(moved);
    }
    if (event.batch.isEmpty()) {
        return event;
    }
    event.kind = rules::TriggerSpec::Event::ChangesZoneAll;
    event.originZone = startzone->getName();
    event.destinationZone = targetzone->getName();
    event.turnPlayerId = game->turn().getActivePlayer();
    return event;
}

/// Keeps the last-known facts of @p source on every ability or trigger token that came from it, so an ability whose
/// source has left the battlefield still reads the keywords it had there (CR 113.7a / 608.2h).
static void recordOfferedSourceFacts(Server_Game *game, const Server_Card *source, const rules::CardFacts &facts)
{
    if (!game || !source) {
        return;
    }
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
        if (!stack) {
            continue;
        }
        for (Server_Card *token : stack->getCards()) {
            if (token && token->isOfferedTrigger() && token->getOfferedTriggerSource() == source &&
                token->getOfferedSourceZoneChanges() == source->getZoneChanges()) {
                token->setOfferedSourceFacts(facts);
            }
        }
    }
}

/// Shared body of the KW-* unknown-cost riders: when @p keyword's cost was not seen paid (the spell's @p owned flag
/// or @p skip says it was, or a copy), tell @p playerId to run the rider by hand if the face prints @p keyword or
/// @p granted accepts the spell.
template <typename Granted>
static void noteUnknownCastRider(Server_Game *game,
                                 const Server_Card *spell,
                                 int playerId,
                                 GameEventStorage &ges,
                                 const QString &keyword,
                                 bool alreadyOwned,
                                 bool skip,
                                 const QString &noticeReason,
                                 Granted &&granted)
{
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!game->getAutomateCardEffects() || !library || spell->isOfferedTrigger() || spell->getFaceDown() ||
        alreadyOwned || skip || spell->getAltCostPaid() >= 0) {
        return;
    }
    serverrules::BoardEvalScope evalScope(game, *library);
    const rules::CardFace *face = serverrules::printedFaceOf(*library, spell);
    const QString prefix = keyword + QLatin1Char(':');
    const bool printed = face && std::any_of(face->keywords.cbegin(), face->keywords.cend(),
                                             [&prefix](const QString &line) { return line.startsWith(prefix); });
    if (!printed && !granted(game, *library, spell)) {
        return;
    }
    const QString lower = keyword.toLower();
    gaplog::noteResolveGap(game, QStringLiteral("trigger:%1-unknown").arg(lower), spell->getName(), {}, {},
                           QStringLiteral("the server didn't see whether the %1 cost was paid").arg(lower),
                           QStringLiteral("trigger"));
    ges.enqueueGameEvent(gaplog::resolveRefusedNotice(-1, effecthandlers::nameOf(spell), {}, noticeReason, true),
                         playerId);
}

/// KW-BLITZ: a spell with blitz, printed or granted, is about to enter and the server didn't see what was paid for it
/// (paid by hand, as a granted blitz always is). Its player is told to run the blitz riders if it was blitzed.
static void noteUnknownBlitz(Server_Game *game, const Server_Card *spell, int playerId, GameEventStorage &ges)
{
    noteUnknownCastRider(
        game, spell, playerId, ges, QStringLiteral("Blitz"), spell->castAs().mode == CastMode::Blitz, false,
        QStringLiteral("if it was cast for its blitz cost, by hand: give it haste, sacrifice it at the beginning of "
                       "the next end step and draw a card when it dies"),
        [](Server_Game *g, const rules::CardScriptLibrary &library, const Server_Card *card) {
            return hasGrantedBlitz(g, library, card);
        });
}

/// KW-DASH: a spell with dash is about to enter and the server didn't see what was paid for it (paid by hand).
/// Its player is told to run the dash riders if it was dashed.
static void noteUnknownDash(Server_Game *game, const Server_Card *spell, int playerId, GameEventStorage &ges)
{
    noteUnknownCastRider(
        game, spell, playerId, ges, QStringLiteral("Dash"), spell->castAs().mode == CastMode::Dash, false,
        QStringLiteral("if it was cast for its dash cost, by hand: give it haste and return it to its owner's hand at "
                       "the beginning of the next end step"),
        [](Server_Game *, const rules::CardScriptLibrary &, const Server_Card *) { return false; });
}

/// KW-WARP: a spell with warp is about to enter and the server didn't see what was paid for it (paid by hand).
/// Its player is told to exile it at the next end step if it was warped.
static void noteUnknownWarp(Server_Game *game, const Server_Card *spell, int playerId, GameEventStorage &ges)
{
    noteUnknownCastRider(
        game, spell, playerId, ges, QStringLiteral("Warp"), spell->castAs().mode == CastMode::Warp, false,
        QStringLiteral("if it was cast for its warp cost, by hand: exile it at the beginning of the next end step, "
                       "then its owner may cast it from exile on a later turn"),
        [](Server_Game *, const rules::CardScriptLibrary &, const Server_Card *) { return false; });
}

/// KW-PROTOTYPE: a card with prototype is about to enter and the server didn't see what was paid for it (paid by
/// hand). It keeps its printed values, so its player is told to correct them if it was cast prototyped.
static void noteUnknownPrototype(Server_Game *game, const Server_Card *spell, int playerId, GameEventStorage &ges)
{
    // A copy token carries the copied spell's prototyped state, so it is never in question.
    noteUnknownCastRider(
        game, spell, playerId, ges, QStringLiteral("Prototype"), spell->castAs().mode == CastMode::Prototype,
        spell->getDestroyOnZoneChange(),
        QStringLiteral("if it was cast for its prototype cost, by hand: give it the prototype power and toughness and "
                       "treat it as the prototype colour and mana value"),
        [](Server_Game *, const rules::CardScriptLibrary &, const Server_Card *) { return false; });
}

Response::ResponseCode Server_AbstractPlayer::moveCard(GameEventStorage &ges,
                                                       Server_CardZone *startzone,
                                                       const QList<const CardToMove *> &_cards,
                                                       Server_CardZone *targetzone,
                                                       int xCoord,
                                                       int yCoord,
                                                       bool fixFreeSpaces,
                                                       bool undoingDraw,
                                                       bool isReversed)
{
    // CR 400.3 / 108.3: a card going to a hand, library or graveyard goes to its owner's. A permanent whose controller
    // is not its owner carries an "Owner: name" line (noteOwnerAnnotation); those cards are moved on to the owner's
    // zone of the same name, and the rest of the batch goes where it was sent.
    {
        const QString targetName = targetzone->getName();
        if (targetName == ZoneNames::HAND || targetName == ZoneNames::DECK || targetName == ZoneNames::GRAVE) {
            QList<const CardToMove *> stay;
            QList<std::pair<Server_CardZone *, const CardToMove *>> redirected;
            for (const CardToMove *cardToMove : _cards) {
                const Server_Card *card = startzone->getCard(cardToMove->card_id());
                Server_CardZone *ownerZone = nullptr;
                if (card && card->getAnnotation().contains(QLatin1String("Owner:"))) {
                    Server_Player *owner =
                        effectsupport::cardOwner(game, card, qobject_cast<Server_Player *>(startzone->getPlayer()));
                    if (owner && owner != targetzone->getPlayer()) {
                        ownerZone = owner->getZones().value(targetName);
                    }
                }
                if (ownerZone) {
                    redirected.append({ownerZone, cardToMove});
                } else {
                    stay.append(cardToMove);
                }
            }
            if (!redirected.isEmpty()) {
                Response::ResponseCode result = Response::RespOk;
                for (const auto &[ownerZone, cardToMove] : redirected) {
                    const CrossOwnerMoves allowOwnerZone(this);
                    const Response::ResponseCode code = moveCard(ges, startzone, {cardToMove}, ownerZone, xCoord,
                                                                 yCoord, fixFreeSpaces, undoingDraw, isReversed);
                    if (code != Response::RespOk && result == Response::RespOk) {
                        result = code;
                    }
                }
                if (!stay.isEmpty()) {
                    const Response::ResponseCode code = moveCard(ges, startzone, stay, targetzone, xCoord, yCoord,
                                                                 fixFreeSpaces, undoingDraw, isReversed);
                    if (code != Response::RespOk && result == Response::RespOk) {
                        result = code;
                    }
                }
                return result;
            }
        }
    }

    // A move that changes the controller is only allowed onto the table, unless a judge or a server effect does it.
    const bool changesController = startzone->getPlayer() != targetzone->getPlayer();
    const bool targetIsTable = targetzone->getType() == ServerInfo_Zone::PublicZone && targetzone->hasCoords();
    if (changesController && !targetIsTable && !isJudge() && !crossOwnerMoves) {
        return Response::RespContextError;
    }

    if (!targetzone->hasCoords()) {
        yCoord = 0;
        if (xCoord <= -1) {
            xCoord = targetzone->getCards().size();
        }
    }

    std::set<MoveCardStruct> cardsToMove;
    QSet<int> cardIdsToMove;
    bool refusedEnter = false;
    QHash<const Server_Card *, int> resolvedRows;
    {
        std::optional<serverrules::BoardEvalScope> rowScope;
        if (targetzone->hasCoords() && yCoord == kAutoTableRow && _cards.size() > 1) {
            if (const rules::CardScriptLibrary *library =
                    game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr) {
                rowScope.emplace(game, *library);
            }
        }
        for (const CardToMove *cardToMove : _cards) {
            // The same card being moved twice would lead to undefined behaviour.
            if (cardIdsToMove.contains(cardToMove->card_id())) {
                continue;
            }
            cardIdsToMove.insert(cardToMove->card_id());

            // Consistency checks. In case the command contains illegal moves, try to resolve the legal ones still.
            int position;
            Server_Card *card = startzone->getCard(cardToMove->card_id(), &position);
            if (!card) {
                return Response::RespNameNotFound;
            }

            // A card that must enter under a player chosen as it enters (CR 614.12) never moves except as a resolving
            // permanent spell that planned the choice (EnterControlHonoured names that one card). Refused here, before
            // anything moves. This covers moves through moveCard only: createTokenCard and make_card_handler.cpp put
            // cards on a battlefield without it (issue #4411).
            // A card moved face down has no abilities (CR 708.2), so no such line applies to it.
            if (targetIsTable && startzone->getName() != ZoneNames::TABLE && card != enterControlHonouredCard &&
                !shouldBeFaceDown(MoveCardStruct{card, position, cardToMove}, startzone, targetzone) &&
                EnterBatch::refuseUnhonourableHandEntry(game, this, card, ges)) {
                refusedEnter = true;
                continue;
            }

            // A card entering face down is a creature with no other type (CR 708.2a): the row must not tell what it is.
            const bool hidesType = yCoord == kAutoTableRow && targetzone->hasCoords() &&
                                   shouldBeFaceDown(MoveCardStruct{card, position, cardToMove}, startzone, targetzone);
            const int resolvedY = hidesType ? rules::tableGridRow({QStringLiteral("Creature")})
                                            : resolveTableRow(game, card, targetzone, yCoord);
            if (violatesAttachmentRules(card, startzone, targetzone, xCoord, resolvedY)) {
                continue;
            }
            // An ability on the stack is never a permanent: it stays put (resolve it, or move it away to decline). A
            // single ability played onto the battlefield is resolved instead (processGameCommand).
            if (game->getAutomateCardEffects() && card->isOfferedTrigger() &&
                targetzone->getName() == ZoneNames::TABLE) {
                continue;
            }

            if (targetzone->hasCoords() && yCoord == kAutoTableRow) {
                resolvedRows.insert(card, resolvedY);
            }
            cardsToMove.insert(MoveCardStruct{card, position, cardToMove});
        }
    }
    // In case all moves were filtered out, abort. A refused enter was already reported to the players.
    if (cardsToMove.empty()) {
        return refusedEnter ? Response::RespOk : Response::RespContextError;
    }

    int xIndex = -1;
    bool revealTopStart = false;
    bool revealTopTarget = false;

    // Automated card effects: the cards of this move are one batch for "whenever one or more cards ..." triggers.
    // Pre-move LKI facts and ability-loss flags are captured once inside zoneBatchBefore's BoardEvalScope before any
    // card leaves startzone, and reused for per-card Dies / ZoneChanged trigger events below.
    QHash<const Server_Card *, PreMoveLki> preMoveLki;
    const TriggerEvent zoneBatch = zoneBatchBefore(game, startzone, targetzone, cardsToMove, &preMoveLki);

    bool isFromBottom = shouldBeFromTheBottom(startzone, cardsToMove);
    const bool autoPlaceX = targetzone->hasCoords() && (xCoord == -1 || yCoord == kAutoTableRow);
    QList<Server_Card *> movedCards;
    movedCards.reserve(static_cast<qsizetype>(cardsToMove.size()));

    auto moveOne = [&](const MoveCardStruct &card) {
        if (startzone->getName() == ZoneNames::STACK && targetzone->getName() == ZoneNames::TABLE) {
            noteUnknownBlitz(game, card.card, targetzone->getPlayer()->getPlayerId(), ges);
            noteUnknownDash(game, card.card, targetzone->getPlayer()->getPlayerId(), ges);
            noteUnknownWarp(game, card.card, targetzone->getPlayer()->getPlayerId(), ges);
            noteUnknownPrototype(game, card.card, targetzone->getPlayer()->getPlayerId(), ges);
        }
        const int cardY = resolvedRows.contains(card.card) ? resolvedRows.value(card.card) : yCoord;
        auto it = preMoveLki.constFind(card.card);
        const PreMoveLki *lki = (it != preMoveLki.constEnd()) ? &it.value() : nullptr;
        // Record pre-move Dies / ZoneChanged trigger events using cached LKI facts before processMoveCard mutates
        // zones.
        if (game->getAutomateCardEffects() && !card.card->isOfferedTrigger()) {
            const bool fromTable = startzone->getName() == ZoneNames::TABLE;
            const bool toTable = targetzone->getName() == ZoneNames::TABLE;
            if (fromTable && !toTable) {
                TriggerEvent diesEv;
                diesEv.kind = rules::TriggerSpec::Event::Dies;
                diesEv.destinationZone = targetzone->getName();
                diesEv.subject = card.card;
                diesEv.subjectZoneChanges = card.card->getZoneChanges();
                serverrules::applyPublicIdentity(diesEv, card.card);
                diesEv.token = card.card->getDestroyOnZoneChange();
                diesEv.destroyed = game->isDestroying();
                diesEv.causerId = game->getDestroyCauser();
                diesEv.controllerId = startzone->getPlayer()->getPlayerId();
                diesEv.ownerId = targetzone->getPlayer()->getPlayerId();
                if (lki && lki->hasDiesFacts) {
                    diesEv.facts = lki->diesFacts;
                    diesEv.copyOrigin = lki->copyOrigin;
                }
                if (lki && lki->hasAbilityLoss) {
                    diesEv.abilitiesLost = lki->abilitiesLost;
                    diesEv.abilitiesLossUnknown = lki->abilitiesLossUnknown;
                }
                if (lki) {
                    diesEv.departedGrants = lki->grants;
                }
                game->noteTriggerEvent(diesEv);
            }
            if (startzone->getName() != targetzone->getName()) {
                const bool shown = startzone->getType() == ServerInfo_Zone::PublicZone ||
                                   targetzone->getType() == ServerInfo_Zone::PublicZone;
                const int startId = startzone->getPlayer()->getPlayerId();
                const int targetId = targetzone->getPlayer()->getPlayerId();
                TriggerEvent zcEv;
                zcEv.kind = rules::TriggerSpec::Event::ZoneChanged;
                zcEv.subject = card.card;
                zcEv.subjectZoneChanges = card.card->getZoneChanges();
                serverrules::applyPublicIdentity(zcEv, card.card, card.cardToMove && card.cardToMove->face_down());
                zcEv.token = card.card->getDestroyOnZoneChange();
                zcEv.originZone = startzone->getName();
                zcEv.destinationZone = targetzone->getName();
                zcEv.spellResolved = startzone->getName() == ZoneNames::STACK && card.card->isSpellResolved();
                zcEv.ownerId = !toTable ? targetId : (!fromTable ? startId : -1);
                zcEv.controllerId = fromTable ? startId : (toTable ? targetId : zcEv.ownerId);
                zcEv.turnPlayerId = game->turn().getActivePlayer();
                if (shown && !zcEv.faceDown) {
                    if (lki && lki->hasZoneFacts) {
                        zcEv.facts = lki->zoneFacts;
                        zcEv.copyOrigin = lki->copyOrigin;
                    }
                    if (fromTable && lki && lki->hasAbilityLoss) {
                        zcEv.abilitiesLost = lki->abilitiesLost;
                        zcEv.abilitiesLossUnknown = lki->abilitiesLossUnknown;
                        zcEv.departedGrants = lki->grants;
                    }
                }
                game->noteTriggerEvent(zcEv);
            }
        }
        if (lki && lki->hasDiesFacts && !card.card->getFaceDown()) {
            recordOfferedSourceFacts(game, card.card, lki->diesFacts);
            game->noteLeftCopyOrigin(card.card, lki->copyOrigin);
        }
        const bool keepsCounters = countersRemainOnLeaving(game, startzone, card.card, lki);
        return processMoveCard(ges, startzone, targetzone, card, xCoord, cardY, xIndex, revealTopStart, revealTopTarget,
                               isReversed, undoingDraw, keepsCounters, autoPlaceX);
    };

    if (isFromBottom) {
        std::ranges::reverse_view reversedCardsToMove{cardsToMove};
        for (auto card : reversedCardsToMove) {
            if (Server_Card *moved = moveOne(card)) {
                movedCards.append(moved);
            }
        }
    } else {
        for (auto card : cardsToMove) {
            if (Server_Card *moved = moveOne(card)) {
                movedCards.append(moved);
            }
        }
    }

    if (!movedCards.isEmpty()) {
        if (startzone->getName() != ZoneNames::TABLE && targetzone->getName() == ZoneNames::TABLE) {
            const quint64 enterTimestamp = game->nextTimestamp();
            for (Server_Card *moved : movedCards) {
                moved->setTimestamp(enterTimestamp);
            }
        }
        onCardsMoved(ges, movedCards, startzone, targetzone);
    }
    if (zoneBatch.kind != rules::TriggerSpec::Event::None) {
        game->noteZoneBatch(zoneBatch);
    }

    if (revealTopStart) {
        revealTopCardIfNeeded(startzone, ges);
    }
    if (targetzone != startzone && revealTopTarget) {
        revealTopCardIfNeeded(targetzone, ges);
    }
    if (undoingDraw) {
        ges.setGameEventContext(Context_UndoDraw());
    } else {
        ges.setGameEventContext(Context_MoveCard());
    }

    if (startzone->hasCoords() && fixFreeSpaces) {
        startzone->fixFreeSpaces(ges);
    }

    return Response::RespOk;
}

/// KW-MUTATE (CR 730.3): a merged permanent that leaves the battlefield puts every component into the zone it went to,
/// each as its own card. The host remembers them (Server_Card::departedMerge) so undoing the leave merges them back.
static void splitMergedComponents(GameEventStorage &ges, Server_Card *host, Server_CardZone *targetzone, int hostIndex)
{
    Server_AbstractPlayer *taker = targetzone->getPlayer();
    const int oldTop = host->getMergedTop(); // takeMergedCards resets it
    const QList<Server_Card *> components = host->takeMergedCards();
    Server_Card::DepartedMerge record;
    record.hostChanges = host->getZoneChanges();
    record.ownerId = taker->getPlayerId();
    record.zone = targetzone->getName();
    record.oldTop = oldTop;
    const bool library = targetzone->getName() == ZoneNames::DECK;
    // The host stays where undoing the leave looks for it (top stays top, bottom stays bottom): components go just
    // below a host that is not last, and just above a host that is. A host alone in the library is both; the
    // components go below it.
    const int size = targetzone->getCards().size();
    const int hostAt = qMin(hostIndex, size - 1);
    const bool hostLast = library && size > 1 && hostAt >= size - 1;
    int at = hostLast ? hostAt - 1 : hostAt;
    for (Server_Card *component : components) {
        if (component->getDestroyOnZoneChange()) {
            // CR 707.10f / 730.3a / 704.5d: a copy (token or spell copy) that changes zones ceases to exist.
            // retire() deletes it, or parks it while an undo entry still names it.
            SnapshotRegistry::retire(targetzone->getPlayer()->getGame(), component);
            continue;
        }
        record.oldIds.append(component->getId());
        component->resetOnZoneChange(ZoneNames::TABLE, targetzone->getName(), !targetzone->hasCoords());
        component->setId(taker->newCardId());
        record.newIds.append(component->getId());
        ++at;
        targetzone->insertCard(component, library ? at : -1, 0);
        const int shownX = library ? at : component->getX();
        ges.enqueueGameEvent(makeCreateTokenEvent(targetzone, component, shownX, 0), taker->getPlayerId());
    }
    host->departedMerge = record;
}

Server_Card *Server_AbstractPlayer::processMoveCard(GameEventStorage &ges,
                                                    Server_CardZone *startzone,
                                                    Server_CardZone *targetzone,
                                                    MoveCardStruct cardStruct,
                                                    int xCoord,
                                                    int yCoord,
                                                    int &xIndex,
                                                    bool &revealTopStart,
                                                    bool &revealTopTarget,
                                                    bool isReversed,
                                                    bool undoingDraw,
                                                    bool keepsCounters,
                                                    bool autoPlaceX)
{
    Server_Card *card = cardStruct.card;
    int originalPosition = cardStruct.position;
    yCoord = resolveTableRow(game, card, targetzone, yCoord);

    bool sourceBeingLookedAt;
    // Mode$ Unattached: an attachment that leaves its host is unattached while it is still in its zone, so the
    // event (noted by setParentCard, which needs the card on a battlefield) names a card that is still there.
    const bool zoneChanging = startzone->getName() != targetzone->getName();
    if (zoneChanging && card->getParentCard()) {
        if (startzone->getName() == ZoneNames::TABLE) {
            // ATTACHED-BY-LKI: a card leaving the battlefield keeps the host it was attached to, for the leaves
            // trigger's `Defined$ AttachedBy <card>` (read back at this zone-change count).
            card->setDepartedAttachedTo(card->getParentCard());
        }
        card->setParentCard(nullptr);
    }
    int position = startzone->removeCard(card, sourceBeingLookedAt);

    // Attachment relationships can be retained when moving a card onto the opponent's table
    if (zoneChanging) {

        // Make a copy of the list because the original one gets modified during the loop
        QList<Server_Card *> attachedCards = card->getAttachedCards();
        const bool hostLeaves = startzone->getName() == ZoneNames::TABLE;
        for (auto &attachedCard : attachedCards) {
            attachedCard->getZone()->getPlayer()->unattachCard(ges, attachedCard);
            if (hostLeaves) {
                attachedCard->setHostLeftBattlefield(true); // #1179: an Aura left this way goes to the graveyard
            }
        }
    }

    const bool tableControlChange = startzone != targetzone && startzone->getName() == ZoneNames::TABLE &&
                                    targetzone->getName() == ZoneNames::TABLE;
    // CONTROL-SPELL (T8-494): a spell moved between players' stack zones changes controller and keeps its cast state
    // and its arrows, exactly like a battlefield control change (the stack-to-stack reset clears neither, but the
    // card-level reset would).
    const bool stackControlChange = startzone != targetzone && startzone->getName() == ZoneNames::STACK &&
                                    targetzone->getName() == ZoneNames::STACK &&
                                    startzone->getPlayer() != targetzone->getPlayer();
    const bool keepsArrows = tableControlChange || stackControlChange;
    QList<int> restoredCounterIds; // COUNTERS-REMAIN: counters the card kept through this move
    QList<PreservedArrow> preservedArrows;

    if (startzone != targetzone) {
        // ACTIVATION-LIMIT: an activated ability taken off the stack other than by resolving was declined or taken
        // back, so its activation does not count for the turn. A trigger's offer is different: it was used up when the
        // trigger happened, so declining it keeps the use (an undo or a refused offer gives it back through
        // effectsupport::withdrawOffers).
        if (card->isActivationCounted() && !card->isResolving() && card->isOfferedAbility() &&
            startzone->getName() == ZoneNames::STACK && targetzone->getName() != ZoneNames::STACK) {
            Server_Card *source = card->getOfferedTriggerSource();
            const int key = card->getOfferedAbility() == rules::kGrantedAbilityOffer
                                ? grantedAbilityLimitKey(card->getOfferedTriggerSvar())
                                : card->getOfferedAbility();
            if (source && source->getActivationCount(key, card->getActivationCountedEpoch()) > 0) {
                source->addActivation(key, card->getActivationCountedEpoch(), -1);
            }
            // The token's own flag is cleared with the rest of the zone-change state (Server_Card::resetOnZoneChange).
        }
        // EXHAUST: taken back by hand gives the use back. A removal while something else resolves is a counter, and a
        // countered ability stays exhausted.
        if (!card->isResolving() && startzone->getName() == ZoneNames::STACK &&
            targetzone->getName() != ZoneNames::STACK && card->getOfferedTriggerSource()) {
            bool countered = false;
            for (Server_AbstractPlayer *p : game->getPlayers().values()) {
                Server_CardZone *stackZone = p->getZones().value(ZoneNames::STACK);
                for (const Server_Card *other : stackZone ? stackZone->getCards() : QList<Server_Card *>()) {
                    countered |= other != card && other->isResolving();
                }
            }
            if (!countered) {
                card->getOfferedTriggerSource()->unexhaust(card);
                if (card->isOfferedAbility()) {
                    game->forgetActivation(card);
                }
            }
        }
        // Buffs that started on a spell follow it onto the battlefield (CR 400.7a). They come back with it only when a
        // resolve is undone: any other move from the battlefield to the stack makes a new object (CR 400.7).
        if ((startzone->getName() == ZoneNames::STACK &&
             (targetzone->getName() == ZoneNames::STACK || targetzone->getName() == ZoneNames::TABLE)) ||
            (startzone->getName() == ZoneNames::TABLE && targetzone->getName() == ZoneNames::STACK &&
             game->isUndoingResolve())) {
            game->buffs().holdStackBuffs(startzone->getPlayer()->getPlayerId(), card->getId(), card);
        }
        // Keep until-end-of-turn buffs attached to this object on a battlefield control change; prune otherwise.
        if (!tableControlChange && startzone->getName() == ZoneNames::TABLE && startzone->getPlayer()) {
            game->buffs().pruneEotBuffsOf(startzone->getPlayer()->getPlayerId(), card->getId(), card);
        }
        if (keepsArrows) {
            preservedArrows = collectAndDeleteArrowsBeforeMove(game, card, ges);
        } else {
            // Delete all arrows from and to the card
            for (auto *player : game->getPlayers().values()) {
                QList<int> arrowsToDelete;
                for (Server_Arrow *arrow : player->getArrows()) {
                    if ((arrow->getStartCard() == card) || (arrow->getTargetItem() == card)) {
                        arrowsToDelete.append(arrow->getId());
                        // FIZZLE-SINGLE-TARGET: a target that was legal and has now left; its spell remembers it had
                        // one.
                        if (arrow->getTargetItem() == card && arrow->getStartCard() != card && arrow->getStartCard() &&
                            arrow->countsWhenTargetLeaves() && arrow->getStartCard()->getZone() &&
                            arrow->getStartCard()->getZone()->getName() == ZoneNames::STACK) {
                            serverrules::noteTargetVanished(game, arrow, startzone);
                        }
                    }
                }
                for (int j : arrowsToDelete) {
                    Event_DeleteArrow event;
                    event.set_arrow_id(j);
                    ges.enqueueGameEvent(event, player->getPlayerId());
                    player->deleteArrow(j);
                }
            }
        }
        // A creature that leaves the battlefield (or changes controller) leaves combat.
        if (game->getCombat().isActive() && startzone->getName() == ZoneNames::TABLE) {
            combat::cardLeft(game, ges, startzone->getPlayer()->getPlayerId(), card->getId());
        }
    }

    if (shouldDestroyOnMove(card, startzone, targetzone)) {
        // A token destroyed on leaving the battlefield never reaches the ordinary move's noteCardEntered below.
        if (startzone->getName() == ZoneNames::TABLE) {
            game->forgetEndStepDutiesOf(card);
        }
        // Clients look the card up in the zone of the player the event names: the one it leaves, who need not be the
        // player making the move (effectsupport::leaveBattlefield).
        Server_AbstractPlayer *holder = startzone->getPlayer();
        Event_DestroyCard event;
        event.set_zone_name(startzone->getName().toStdString());
        event.set_card_id(static_cast<google::protobuf::uint32>(card->getId()));
        if (card->isOfferedTrigger()) {
            event.set_ability_token(true);
        }
        ges.enqueueGameEvent(event, holder->getPlayerId());

        if (Server_Card *stashedCard = card->takeStashedCard()) {
            stashedCard->setId(holder->newCardId());
            ges.enqueueGameEvent(makeCreateTokenEvent(startzone, stashedCard, card->getX(), card->getY()),
                                 holder->getPlayerId());
            SnapshotRegistry::retire(game, card);
            card = stashedCard;
        } else {
            SnapshotRegistry::retire(game, card);
            card = nullptr;
        }
    }

    if (card) {
        ++xIndex;
        int newX = isReversed ? targetzone->getCards().size() - xCoord + xIndex : xCoord + xIndex;

        bool faceDown = shouldBeFaceDown(cardStruct, startzone, targetzone);
        // FACES-S: the "On an adventure" mark is the server's and only means something in exile.
        if (startzone->getName() == ZoneNames::EXILE && card->getAnnotation() == QLatin1String("On an adventure")) {
            card->setAnnotation(QString());
        }

        const CardToMove *toMove = cardStruct.cardToMove;
        QString effectiveActiveFace;
        if (toMove && toMove->has_active_face()) {
            const QString requested = QString::fromStdString(toMove->active_face());
            effectiveActiveFace = requested.size() > MAX_NAME_LENGTH ? QString() : requested;
        } else if (startzone->getName() == ZoneNames::STACK || tableControlChange) {
            effectiveActiveFace = card->getActiveFace();
        }
        // The card's recorded owner, read before the reset below wipes the annotation that names it.
        const QString recordedOwner = ownerNameIn(card->getAnnotation());
        if (!keepsArrows) {
            // The one place the card's per-card state is cleared for this move; a target without coordinates also wipes
            // the board attributes. Only a move between the stack and the battlefield keeps the active face.
            // COUNTERS-REMAIN: a card whose own line says so keeps its counters to any zone but a hand or library.
            const QMap<int, int> keptCounters = card->getCounters();
            const QMap<int, QString> keptTypes = card->getCounterTypes();
            const int zoneChangesBefore = card->getZoneChanges();
            card->resetOnZoneChange(startzone->getName(), targetzone->getName(), !targetzone->hasCoords());
            if (startzone->getName() == ZoneNames::STACK && targetzone->getName() == ZoneNames::TABLE) {
                game->restampExiledWithRecords(card, zoneChangesBefore, card->getZoneChanges());
            }
            if (keepsCounters && !keptCounters.isEmpty() && targetzone->getName() != QLatin1String(ZoneNames::HAND) &&
                targetzone->getName() != QLatin1String(ZoneNames::DECK)) {
                for (auto it = keptCounters.constBegin(); it != keptCounters.constEnd(); ++it) {
                    restoredCounterIds.append(it.key());
                    if (keptTypes.contains(it.key())) {
                        (void)card->setCounterWithType(it.key(), keptTypes.value(it.key()), it.value());
                    } else {
                        (void)card->setCounter(it.key(), it.value());
                    }
                }
            }
            if (startzone->getName() != targetzone->getName()) {
                game->noteCardEntered(card, startzone->getName()); // THIS-TURN-ENTERED
            }
        }
        // RING-TEMPTS: a Ring-bearer another player gains control of stops being the Ring-bearer (CR 701.54c).
        if (startzone->getPlayer() != targetzone->getPlayer()) {
            card->setRingBearer(false);
        }

        // The new id comes first: the zone reports the card to the stack order under the id it is inserted with.
        const int oldCardId = card->getId();
        const bool controlChange = targetzone->getPlayer() != startzone->getPlayer() && keepsArrows;
        if (controlChange) {
            // #4501: keep the id the card had for the player it leaves, so a return to that player can give it back.
            card->rememberPreviousCardId(startzone->getPlayer()->getPlayerId(), oldCardId);
        }
        if ((faceDown && (startzone != targetzone)) || (targetzone->getPlayer() != startzone->getPlayer())) {
            const int previousId = controlChange ? rememberedCardIdFor(card, targetzone->getPlayer()) : -1;
            if (previousId >= 0) {
                card->setId(previousId);
                game->markRewindResync();
            } else {
                card->setId(targetzone->getPlayer()->newCardId());
            }
        }
        if (tableControlChange) {
            if (card->getParentCard()) {
                newX = -1;
            } else if (!card->getAttachedCards().isEmpty() && !targetzone->isColumnEmpty(newX, yCoord)) {
                newX = targetzone->getEmptyGridColumn(yCoord);
            } else if (autoPlaceX) {
                newX =
                    serverrules::autoGridColumn(game, targetzone, card, yCoord, faceDown, false, effectiveActiveFace);
            } else {
                newX = targetzone->getFreeGridColumn(newX, yCoord, card->getName(), faceDown);
            }
        } else if (targetzone->hasCoords()) {
            if (autoPlaceX) {
                newX =
                    serverrules::autoGridColumn(game, targetzone, card, yCoord, faceDown, false, effectiveActiveFace);
            } else {
                newX = targetzone->getFreeGridColumn(newX, yCoord, card->getName(), faceDown);
            }
        }
        targetzone->insertCard(card, newX, yCoord);
        if (!keepsArrows && startzone->getName() != targetzone->getName() &&
            targetzone->getName() == ZoneNames::EXILE) {
            card->setExiledByPlayerId(game->getResolvingControllerId()); // EXILED-BY-YOU
        }
        if (startzone != targetzone) {
            game->buffs().settleStackBuffs(card);
        }
        // FREEFORM: a battlefield move may carry where the card sits in freeform view; any other move clears it.
        if (targetzone->getName() == ZoneNames::TABLE && toMove && toMove->has_free_x() && toMove->has_free_y()) {
            card->setFreePosition(std::clamp(toMove->free_x(), 0, 1000), std::clamp(toMove->free_y(), 0, 1000));
        } else {
            card->setFreePosition(-1, -1);
        }
        int targetLookedCards = targetzone->getCardsBeingLookedAt();
        bool sourceKnownToPlayer = isReversed || (sourceBeingLookedAt && !card->getFaceDown());
        if (targetzone->getType() == ServerInfo_Zone::HiddenZone && targetLookedCards >= newX) {
            if (sourceKnownToPlayer) {
                targetLookedCards += 1;
            } else {
                targetLookedCards = newX;
            }
            targetzone->setCardsBeingLookedAt(targetLookedCards);
        }

        bool targetHiddenToOthers = faceDown || (targetzone->getType() != ServerInfo_Zone::PublicZone);
        bool sourceHiddenToOthers = card->getFaceDown() || (startzone->getType() != ServerInfo_Zone::PublicZone);

        card->setFaceDown(faceDown);
        if (faceDown && startzone->getName() == ZoneNames::STACK && targetzone->getName() == ZoneNames::TABLE) {
            // CR 702.168a: a face-down spell of a card with Disguise was cast for its disguise cost. A card put on the
            // battlefield any other way was not, and is not asked.
            const rules::CardScriptLibrary *library =
                game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (library && hasDisguise(*library, card)) {
                card->setFaceDownBy(FaceDownBy::Disguise);
            }
        }

        enqueueMoveCardEvents(ges, playerId, startzone, targetzone, card, oldCardId, position, sourceBeingLookedAt,
                              sourceKnownToPlayer, targetHiddenToOthers, sourceHiddenToOthers, newX, yCoord, faceDown);

        // COUNTERS-REMAIN: clients clear a card's counters when it lands in a pile zone, so the counters it kept are
        // announced on the card's new id and zone once the move event has gone out.
        for (const int counterId : restoredCounterIds) {
            Event_SetCardCounter counterEvent;
            counterEvent.set_zone_name(targetzone->getName().toStdString());
            counterEvent.set_card_id(card->getId());
            counterEvent.set_counter_id(counterId);
            counterEvent.set_counter_value(card->getCounters().value(counterId));
            const QString counterType = card->getCounterType(counterId);
            if (!counterType.isEmpty()) {
                counterEvent.set_counter_type(counterType.toStdString());
            }
            ges.enqueueGameEvent(counterEvent, targetzone->getPlayer()->getPlayerId());
        }

        if (keepsArrows) {
            emitPreservedArrows(ges, preservedArrows);
        }
        if (tableControlChange) {
            emitNativeAttachIfAttached(ges, card, targetzone);
            syncEotBuffsOnControlChange(game, startzone->getPlayer()->getPlayerId(), oldCardId,
                                        targetzone->getPlayer()->getPlayerId(), card->getId());
        }

        if (originalPosition == 0) {
            revealTopStart = true;
        }
        if (newX == 0) {
            revealTopTarget = true;
        }

        noteOwner(ges, card, recordedOwner, startzone, targetzone);

        if (zoneChanging && startzone->getName() == ZoneNames::TABLE && targetzone->getName() != ZoneNames::TABLE &&
            !targetzone->hasCoords() && card->isMerged()) {
            splitMergedComponents(ges, card, targetzone, newX);
        }

        // handle side effects for this card
        onCardBeingMoved(ges, cardStruct, startzone, targetzone, undoingDraw);
    }

    return card;
}

void Server_AbstractPlayer::onCardsMoved(GameEventStorage & /*ges*/,
                                         const QList<Server_Card *> & /*movedCards*/,
                                         Server_CardZone * /*startzone*/,
                                         Server_CardZone * /*targetzone*/)
{
}

void Server_AbstractPlayer::onCardBeingMoved(GameEventStorage &ges,
                                             const MoveCardStruct &cardStruct,
                                             Server_CardZone *startzone,
                                             Server_CardZone *targetzone,
                                             bool /*undoingDraw*/)
{
    Server_Card *card = cardStruct.card;
    const CardToMove *thisCardProperties = cardStruct.cardToMove;

    // set card to be tapped
    if (thisCardProperties->tapped()) {
        setCardAttrHelper(ges, targetzone->getPlayer()->getPlayerId(), targetzone->getName(), card->getId(), AttrTapped,
                          "1");
    }

    // A permanent that arrives on the battlefield (or changes controller) is summoning sick until its controller's
    // next turn begins. Reported whether or not card effects are automated: it is information, not automation.
    if (targetzone->getName() == ZoneNames::TABLE && startzone != targetzone) {
        card->setControlStamp(game->nextTimestamp()); // ECHO: came under this player's control now
    }
    if (targetzone->getName() == ZoneNames::TABLE && startzone != targetzone && !card->getSummoningSick()) {
        targetzone->getPlayer()->setCardAttrHelper(ges, targetzone->getPlayer()->getPlayerId(), targetzone->getName(),
                                                   card->getId(), AttrSummoningSick, "1");
    }

    // The face the card is cast or played as. Only the stack and the battlefield show a face; anywhere else the
    // card has already lost it (Server_Card::resetState).
    if (targetzone->getName() == ZoneNames::STACK || targetzone->getName() == ZoneNames::TABLE) {
        if (thisCardProperties->has_active_face()) {
            const QString requested = QString::fromStdString(thisCardProperties->active_face());
            card->setActiveFace(requested.size() > MAX_NAME_LENGTH ? QString() : requested);
        }
        if (!card->getActiveFace().isEmpty() && !card->getFaceDown()) {
            setCardAttrHelper(ges, targetzone->getPlayer()->getPlayerId(), targetzone->getName(), card->getId(),
                              AttrActiveFace, card->getActiveFace());
        }
    }
    // TRIGGER-MODES-4: a Room entering with its half chosen has that door unlocked (after the face is set).
    if (targetzone->getName() == ZoneNames::TABLE && startzone->getName() != ZoneNames::TABLE) {
        unlockDoorAndNoteFully(game, card);
    }
    // SPEED: a permanent with "Start your engines!" entering gives its controller speed 1 if they have none.
    if (targetzone->getName() == ZoneNames::TABLE && startzone->getName() != ZoneNames::TABLE && !card->getFaceDown() &&
        game->getAutomateCardEffects()) {
        if (auto *enterer = qobject_cast<Server_Player *>(targetzone->getPlayer())) {
            const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
            const rules::CardFace *face = library ? serverrules::faceOf(*library, card) : nullptr;
            if (face && face->keywords.contains(QStringLiteral("Start your engines"))) {
                enterer->startYourEngines(ges);
            }
        }
    }

    // set card pt
    QString ptString = QString::fromStdString(thisCardProperties->pt());
    if (!ptString.isEmpty()) {
        setCardAttrHelper(ges, targetzone->getPlayer()->getPlayerId(), targetzone->getName(), card->getId(), AttrPT,
                          ptString);
        // The P/T the client sends with a card entering the battlefield is the card's base for automated
        // P/T (a card with a script uses the script's instead).
        if (targetzone->getName() == ZoneNames::TABLE) {
            card->setBasePT(ptString);
        }
    }
}

void Server_AbstractPlayer::noteOwner(GameEventStorage &ges,
                                      Server_Card *card,
                                      const QString &recordedOwner,
                                      const Server_CardZone *startzone,
                                      const Server_CardZone *targetzone)
{
    noteOwnerAnnotation(ges, card, recordedOwner, startzone, targetzone);
}

bool serverrules::changeController(Server_Game *game,
                                   Server_Card *card,
                                   Server_Player *to,
                                   GameEventStorage &ges,
                                   bool allowAttached)
{
    if (!game || !card || !to) {
        return false;
    }
    Server_CardZone *from = card->getZone();
    Server_AbstractPlayer *fromPlayer = from ? from->getPlayer() : nullptr;
    Server_CardZone *target = to->getZones().value(ZoneNames::TABLE);
    if (!from || !fromPlayer || !target || from->getName() != ZoneNames::TABLE ||
        from->getCard(card->getId()) != card) {
        return false;
    }
    if (fromPlayer == to) {
        return true;
    }
    if (!allowAttached && (card->getParentCard() || !card->getAttachedCards().isEmpty())) {
        return false;
    }

    const int oldCardId = card->getId();
    const QString recordedOwner = ownerNameIn(card->getAnnotation());
    // #4501: remember the id the card has for the player it leaves, so a return can give it back when it is free.
    card->rememberPreviousCardId(fromPlayer->getPlayerId(), oldCardId);

    // Preserve incident arrows around Event_MoveCard without bumping vanishedTargets.
    const QList<PreservedArrow> preservedArrows = collectAndDeleteArrowsBeforeMove(game, card, ges);

    // CR 506.4: a permanent changing controller leaves combat.
    if (game->getCombat().isActive()) {
        combat::cardLeft(game, ges, fromPlayer->getPlayerId(), oldCardId);
    }

    bool sourceBeingLookedAt = false;
    from->removeCard(card, sourceBeingLookedAt);

    const int yCoord = resolveTableRow(game, card, target, kAutoTableRow);
    const int newX = card->getParentCard() ? -1 : target->getEmptyGridColumn(yCoord);
    const bool faceDown = card->getFaceDown();

    // CR 701.54c: a Ring-bearer another player gains control of stops being the Ring-bearer.
    card->setRingBearer(false);
    card->setFreePosition(-1, -1);
    const int previousId = rememberedCardIdFor(card, to);
    if (previousId >= 0) {
        card->setId(previousId);
        game->markRewindResync();
    } else {
        card->setId(to->newCardId());
    }
    target->insertCard(card, newX, yCoord);

    enqueueMoveCardEvents(ges, fromPlayer->getPlayerId(), from, target, card, oldCardId, -1, false, false, faceDown,
                          faceDown, newX, yCoord, faceDown);

    emitPreservedArrows(ges, preservedArrows);
    emitNativeAttachIfAttached(ges, card, target);
    // Keep non-perpetual EOT buffs attached to this object across the battlefield control change.
    syncEotBuffsOnControlChange(game, fromPlayer->getPlayerId(), oldCardId, to->getPlayerId(), card->getId());

    noteOwnerAnnotation(ges, card, recordedOwner, from, target);

    card->setControlStamp(game->nextTimestamp()); // ECHO: came under the new controller's control now
    // CR 302.6: a permanent whose controller changed is summoning sick until the new controller's turn begins.
    if (!card->getSummoningSick()) {
        to->setCardAttrHelper(ges, to->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrSummoningSick,
                              QStringLiteral("1"));
    }

    ges.setGameEventContext(Context_MoveCard());
    if (from->hasCoords()) {
        from->fixFreeSpaces(ges);
    }
    if (target->getCards().contains(card)) {
        game->noteControllerChanged(card, fromPlayer->getPlayerId()); // Mode$ ChangesController
    }
    return target->getCards().contains(card);
}

void Server_AbstractPlayer::revealTopCardIfNeeded(Server_CardZone *zone, GameEventStorage &ges)
{
    if (zone->getCards().isEmpty()) {
        return;
    }
    // The zone's own player, not the one moving the card: an effect may take a card from another player's library, and
    // only that library's player may look at the next one.
    const int ownerId = zone->getPlayer()->getPlayerId();
    if (zone->getAlwaysRevealTopCard()) {
        Event_RevealCards revealEvent;
        revealEvent.set_zone_name(zone->getName().toStdString());
        revealEvent.add_card_id(0);
        zone->getCards().first()->getInfo(revealEvent.add_cards());

        ges.enqueueGameEvent(revealEvent, ownerId);
        return;
    }
    if (zone->getAlwaysLookAtTopCard()) {
        Event_DumpZone dumpEvent;
        dumpEvent.set_zone_owner_id(ownerId);
        dumpEvent.set_zone_name(zone->getName().toStdString());
        dumpEvent.set_number_cards(1);
        ges.enqueueGameEvent(dumpEvent, ownerId, GameEventStorageItem::SendToOthers, ownerId);

        Event_RevealCards revealEvent;
        revealEvent.set_zone_name(zone->getName().toStdString());
        revealEvent.set_number_of_cards(1);
        revealEvent.add_card_id(0);
        zone->getCards().first()->getInfo(revealEvent.add_cards());
        ges.enqueueGameEvent(revealEvent, ownerId, GameEventStorageItem::SendToPrivate, ownerId);
    }
}

void Server_AbstractPlayer::unattachCard(GameEventStorage &ges, Server_Card *card)
{
    Server_CardZone *zone = card->getZone();
    Server_Card *parentCard = card->getParentCard();
    card->setParentCard(nullptr);
    // KW-BESTOW (CR 702.103f): a bestowed Aura that comes off its host is a creature again.
    if (card->castAs().mode == CastMode::Bestow) {
        card->clearCastMode(CastMode::Bestow);
        serverrules::invalidateActiveEvalCache(game);
    }

    ges.enqueueGameEvent(makeAttachCardEvent(card), playerId);

    auto *cardToMove = new CardToMove;
    cardToMove->set_card_id(card->getId());
    moveCard(ges, zone, QList<const CardToMove *>() << cardToMove, zone, -1, card->getY(), card->getFaceDown());
    delete cardToMove;

    if (parentCard->getZone()) {
        parentCard->getZone()->updateCardCoordinates(parentCard, parentCard->getX(), parentCard->getY());
    }
}

Response::ResponseCode Server_AbstractPlayer::setCardAttrHelper(GameEventStorage &ges,
                                                                int targetPlayerId,
                                                                const QString &zoneName,
                                                                int cardId,
                                                                CardAttribute attribute,
                                                                const QString &attrValue,
                                                                Server_Card *unzonedCard)
{
    Server_CardZone *zone = getZones().value(zoneName);
    if (!zone) {
        return Response::RespNameNotFound;
    }
    // The stack has no coordinates, but a spell on it can be a split half or an MDFC's back, and it carries the modes
    // its caster chose (MODES-AT-CAST) as an annotation.
    if (!zone->hasCoords() &&
        !((attribute == AttrActiveFace || attribute == AttrAnnotation) && zone->getName() == ZoneNames::STACK)) {
        return Response::RespContextError;
    }

    if (attribute == AttrActiveFace && cardId == -1) {
        return Response::RespInvalidCommand; // would reveal the face of every face-down card in the zone
    }

    // PHASING: only a permanent on a battlefield phases, one at a time; the cards attached to it follow it.
    if (attribute == AttrPhasedOut) {
        Server_Card *card = unzonedCard == nullptr ? zone->getCard(cardId) : unzonedCard;
        if (cardId == -1 || zone->getName() != ZoneNames::TABLE) {
            return Response::RespInvalidCommand;
        }
        if (!card) {
            return Response::RespNameNotFound;
        }
        phasing::setByHand(ges, card, attrValue == QLatin1String("1"));
        return Response::RespOk;
    }

    QString result;
    QList<Server_Card *> keptTapped; // PHASING: phased-out cards an untap-all left tapped
    QList<Server_Card *> usedMarks;  // PUMP-HIDDEN-KW: cards whose one-shot doesn't-untap mark this untap-all used up
    if (cardId == -1) {
        QListIterator<Server_Card *> CardIterator(zone->getCards());
        while (CardIterator.hasNext()) {
            Server_Card *each = CardIterator.next();
            // A phased-out permanent does not untap (automated games; by hand the player decides).
            if (attribute == AttrTapped && attrValue != QLatin1String("1") && game->getAutomateCardEffects() &&
                each->getPhasedOut()) {
                if (each->getTapped()) {
                    keptTapped.append(each);
                }
                continue;
            }
            // #2013: the server's untap step kept this tapped this turn; an old client's untap-all echo leaves it so.
            if (attribute == AttrTapped && attrValue != QLatin1String("1") && game->getAutomateCardEffects() &&
                each->getTapped() && game->keptTappedByServerUntap(getPlayerId(), each)) {
                keptTapped.append(each);
                continue;
            }
            // PUMP-HIDDEN-KW: "doesn't untap during its controller's next untap step" uses up this untap-all: the
            // permanent stays as it is and the mark is gone.
            if (attribute == AttrTapped && attrValue != QLatin1String("1") && game->getAutomateCardEffects() &&
                each->getDoesntUntap() && each->getDoesntUntapOnce()) {
                each->setDoesntUntap(false);
                each->setDoesntUntapOnce(false);
                usedMarks.append(each);
                if (each->getTapped()) {
                    keptTapped.append(each);
                }
                continue;
            }
            result = each->setAttribute(attribute, attrValue, true);
            if (result.isNull()) {
                return Response::RespInvalidCommand;
            }
        }
        if (attribute == AttrTapped && attrValue != QLatin1String("1")) {
            game->forgetServerUntapKeep(getPlayerId()); // #2013: only the first untap-all is taken as the echo
        }
    } else {
        Server_Card *card = unzonedCard == nullptr ? zone->getCard(cardId) : unzonedCard;
        if (!card) {
            return Response::RespNameNotFound;
        }
        result = card->setAttribute(attribute, attrValue, false);
        if (result.isNull()) {
            return Response::RespInvalidCommand;
        }
        if (attribute == AttrActiveFace && card->getFaceDown()) {
            return Response::RespOk; // remembered, but a face-down card shows nothing; the flip up tells everyone
        }
    }

    Event_SetCardAttr event;
    event.set_zone_name(zone->getName().toStdString());
    if (cardId != -1) {
        event.set_card_id(cardId);
    }
    event.set_attribute(attribute);
    event.set_attr_value(result.toStdString());
    ges.enqueueGameEvent(event, targetPlayerId);
    for (const Server_Card *used : usedMarks) {
        Event_SetCardAttr markEvent;
        markEvent.set_zone_name(zone->getName().toStdString());
        markEvent.set_card_id(used->getId());
        markEvent.set_attribute(AttrDoesntUntap);
        markEvent.set_attr_value("0");
        ges.enqueueGameEvent(markEvent, targetPlayerId);
    }
    for (const Server_Card *kept : keptTapped) { // tell clients the untap-all skipped these
        Event_SetCardAttr keptEvent;
        keptEvent.set_zone_name(zone->getName().toStdString());
        keptEvent.set_card_id(kept->getId());
        keptEvent.set_attribute(AttrTapped);
        keptEvent.set_attr_value("1");
        ges.enqueueGameEvent(keptEvent, targetPlayerId);
    }

    // Taking a declared attacker off attacking by hand takes it out of combat.
    if (attribute == AttrAttacking && attrValue != "1" && game->getCombat().isActive()) {
        if (cardId == -1) {
            if (zone->getName() != ZoneNames::TABLE) {
                return Response::RespOk;
            }
            for (const Server_Card *each : zone->getCards()) {
                combat::cardLeft(game, ges, playerId, each->getId(), true);
            }
        } else {
            combat::cardLeft(game, ges, playerId, cardId, true);
        }
    }

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdConcede(const Command_Concede & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    setConceded(true);
    // CR 722: a conceded controller or controlled player ends that control; everyone's state names who controls whom.
    if (game->turn().dropTurnControlOf(playerId)) {
        game->markRewindResync();
    }
    undoentries::forgetHistory(game);
    game->cancelPromptFor(playerId, ges);
    if (game->getAutomateCardEffects()) {
        // Mode$ LosesGame is offered now: the losing player's zones are gone by the end of the command.
        game->notePlayerEvent(rules::TriggerSpec::Event::LosesGame, playerId);
        game->offerTriggers(ges);
        game->returnCardsFromPlayer(ges, this);
        game->removeArrowsRelatedToPlayer(ges, this);
        game->unattachCards(ges, this);
        clearZones();
        game->recomputeStatics(ges);
        // What that ended raised events (a held permanent phasing in tapped): offered with this command.
        game->offerTriggers(ges);
    } else {
        game->removeArrowsRelatedToPlayer(ges, this);
        game->unattachCards(ges, this);
        game->returnCardsFromPlayer(ges, this);
        clearZones();
    }
    undoentries::forgetHistory(game); // what the steps above recorded

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_conceded(true);
    ges.enqueueGameEvent(event, playerId);
    ges.setGameEventContext(Context_Concede());

    // If this player is active, nextTurn() sends the next holder's designation immediately, before
    // the caller flushes `ges`. Flush the clear first so clients never see two simultaneous holders.
    if (game->turn().getActivePlayer() == playerId) {
        GameEventStorage designationGes;
        game->passDesignationsFrom(playerId, designationGes);
        designationGes.sendToGame(game);
    } else {
        game->passDesignationsFrom(playerId, ges);
    }

    game->stopGameIfFinished();
    if (game->getGameStarted() && (game->turn().getActivePlayer() == playerId)) {
        game->turn().nextTurn();
    }
    game->finishPregameIfReady(); // a conceding player no longer delays the others' keeps

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::cmdUnconcede(const Command_Unconcede & /*cmd*/,
                                                           ResponseContainer & /*rc*/,
                                                           GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (!conceded) {
        return Response::RespContextError;
    }

    setConceded(false);
    undoentries::forgetHistory(game);

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_conceded(false);
    ges.enqueueGameEvent(event, playerId);
    ges.setGameEventContext(Context_Unconcede());

    setupZones();

    game->sendGameStateToPlayers();

    return Response::RespOk;
}

namespace card_printing
{
bool isAcceptableProviderId(const QString &providerId)
{
    // A Scryfall id or an art-pack uuid: short, no spaces or markup. Empty clears the choice.
    static const QRegularExpression allowed(QStringLiteral("^[A-Za-z0-9._:-]{0,64}$"));
    return allowed.match(providerId).hasMatch();
}
} // namespace card_printing

Response::ResponseCode Server_AbstractPlayer::cmdSetCardPrinting(const Command_SetCardPrinting &cmd,
                                                                 ResponseContainer & /*rc*/,
                                                                 GameEventStorage &ges)
{
    // IN-GAME-PRINTING: a display choice for the player's own cards, shown to everyone. Not a game action: no undo,
    // no priority, and allowed with automation off. A judge can't choose someone else's art.
    if (ges.getForcedByJudge() != -1) {
        return Response::RespFunctionNotAllowed;
    }
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    const QString providerId = nameFromStdString(cmd.provider_id());
    if (!card_printing::isAcceptableProviderId(providerId)) {
        return Response::RespInvalidCommand;
    }
    const QString zoneName = nameFromStdString(cmd.zone());
    Server_CardZone *zone = zones.value(zoneName);
    if (!zone) {
        return Response::RespNameNotFound; // only this player's own zones: other players' cards aren't theirs to change
    }
    Server_Card *card = zone->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }
    if (card->getFaceDown()) {
        return Response::RespContextError; // its identity is hidden; so is its art
    }
    if (card->getProviderId() == providerId) {
        return Response::RespOk;
    }
    card->setProviderId(providerId);

    Event_SetCardPrinting event;
    event.set_zone_name(zoneName.toStdString());
    event.set_card_id(card->getId());
    event.set_provider_id(providerId.toStdString());
    if (zone->getType() == ServerInfo_Zone::PublicZone) {
        ges.enqueueGameEvent(event, playerId);
    } else {
        // A hand or library card: only its holder sees it now; the next move that shows it carries the printing.
        ges.enqueueGameEvent(event, playerId, GameEventStorageItem::SendToPrivate, playerId);
    }
    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::cmdSetFreeformBattlefield(const Command_SetFreeformBattlefield &cmd,
                                                                        ResponseContainer & /*rc*/,
                                                                        GameEventStorage &ges)
{
    // A display preference: refused for a judge acting on someone else's behalf, allowed with automation off,
    // at any time (lobby or in game), and never part of undo.
    if (ges.getForcedByJudge() != -1) {
        return Response::RespFunctionNotAllowed;
    }
    if (freeformBattlefield == cmd.enabled()) {
        return Response::RespOk;
    }
    freeformBattlefield = cmd.enabled();

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_freeform_battlefield(freeformBattlefield);
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdReadyStart(const Command_ReadyStart &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!deck || game->getGameStarted()) {
        return Response::RespContextError;
    }

    if (readyStart == cmd.ready() && !cmd.force_start()) {
        return Response::RespContextError;
    }

    // Only the host forces the start; anyone else is refused before anything changes.
    if (cmd.force_start() && game->getHostId() != playerId) {
        return Response::RespFunctionNotAllowed;
    }

    setReadyStart(cmd.ready());

    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_ready_start(cmd.ready());
    ges.enqueueGameEvent(event, playerId);
    ges.setGameEventContext(Context_ReadyStart());

    if (cmd.force_start()) {
        game->startGameIfReady(true);
    } else if (cmd.ready()) {
        game->startGameIfReady(false);
    }

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdRollDie(const Command_RollDie &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges) const
{
    if (conceded) {
        return Response::RespContextError;
    }

    const auto validatedSides = static_cast<int>(std::min(std::max(cmd.sides(), MINIMUM_DIE_SIDES), MAXIMUM_DIE_SIDES));
    const auto validatedDiceToRoll =
        static_cast<int>(std::min(std::max(cmd.count(), MINIMUM_DICE_TO_ROLL), MAXIMUM_DICE_TO_ROLL));

    Event_RollDie event;
    event.set_sides(validatedSides);
    for (auto i = 0; i < validatedDiceToRoll; ++i) {
        const auto roll = rng->rand(1, validatedSides);
        if (i == 0) {
            // Backwards compatibility
            event.set_value(roll);
        }
        event.add_values(roll);
    }
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

/// CAST-OTHERS: one cast of another player's card, with what it used up. Dropped once the spell is another object.
struct BorrowedCast
{
    QPointer<QObject> card;
    int zoneChanges = 0; ///< of the card while it is this spell
    int epoch = 0;       ///< Server_Game::getTurnHistoryEpoch() of the cast
    int cardIdBefore = -1;
    const Server_CardZone *zone = nullptr; ///< where it was cast from; compared only
    int position = 0;
    bool faceDown = false;       ///< it was exiled face down, and lies so again if the cast is taken back
    int castsBefore = 0;         ///< entries in this turn's cast history before the cast
    bool land = false;           ///< a land played onto the battlefield, not a spell cast
    int landPlaysBefore = 0;     ///< the player's land plays this turn before a land play
    QList<StackRef> stackBefore; ///< a land play: the stack before it (its trigger offers must be gone again)
    int resolvesBefore = 0;      ///< a land play: Server_Game::getResolvesRecorded() before it (nothing resolved since)
    int manaActionsBefore = 0;   ///< a land play: getManaActionsRecorded() before it (no mana made since)
    /// The stored permissions for the card and those sharing a limit with them, each with its card and that card's
    /// zone-change count.
    struct Grant
    {
        serverrules::PlayPermission permission;
        QPointer<QObject> card;
        int zoneChanges = 0;
    };
    QList<Grant> grants;
    QList<EffectStatic> effects; ///< the effects that remembered the card in that zone
};

/// Whether the chosen face is a land.
static bool isLandFace(const serverrules::FaceChoice &choice)
{
    return choice && choice.script->faces.at(choice.face).types.split(QLatin1Char(' ')).contains(QLatin1String("Land"));
}

bool Server_AbstractPlayer::isPermittedPlay(const Command_MoveCard &cmd,
                                            Server_CardZone *startZone,
                                            Server_CardZone *targetZone) const
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!game->getAutomateCardEffects() || !library || startZone->getPlayer() == this ||
        targetZone->getPlayer() != this || cmd.cards_to_move().card_size() != 1 ||
        (startZone->getName() != ZoneNames::GRAVE && startZone->getName() != ZoneNames::EXILE)) {
        return false;
    }
    const CardToMove &toMove = cmd.cards_to_move().card(0);
    const Server_Card *card = startZone->getCard(toMove.card_id());
    if (!card || toMove.face_down()) {
        return false;
    }
    // A permission to cast a card is none to play the land on its back, so both faces must agree.
    const bool land = isLandFace(serverrules::chooseFace(*library, card));
    if (land != isLandFace(serverrules::chooseFace(*library, card, QString::fromStdString(toMove.active_face()))) ||
        targetZone->getName() != (land ? ZoneNames::TABLE : ZoneNames::STACK)) {
        return false;
    }
    const QList<serverrules::PlayPermission> permissions = serverrules::playPermissionsOf(game, *library, playerId);
    return std::any_of(permissions.begin(), permissions.end(), [&](const serverrules::PlayPermission &p) {
        // A card exiled face down is cast (face up) only through a permission that was made for it face down.
        return p.cardId == card->getId() && p.zone == startZone->getName() &&
               p.cardPlayerId == startZone->getPlayer()->getPlayerId() && (!card->getFaceDown() || p.faceDownCard);
    });
}

Response::ResponseCode Server_AbstractPlayer::playBorrowedCard(const Command_MoveCard &cmd,
                                                               Server_CardZone *startZone,
                                                               Server_CardZone *targetZone,
                                                               GameEventStorage &ges)
{
    const CardToMove &toMove = cmd.cards_to_move().card(0);
    const auto cast = QSharedPointer<BorrowedCast>::create();
    Server_Card *card = startZone->getCard(toMove.card_id(), &cast->position);
    const int ownerId = startZone->getPlayer()->getPlayerId();
    cast->card = card;
    cast->faceDown = card->getFaceDown();
    cast->epoch = game->getTurnHistoryEpoch();
    cast->cardIdBefore = card->getId();
    cast->zone = startZone;
    cast->castsBefore = int(game->getTurnHistory()->casts.size());
    cast->stackBefore = game->stack().getStackOrder();
    cast->resolvesBefore = game->getResolvesRecorded();
    cast->manaActionsBefore = getManaActionsRecorded();

    const QList<serverrules::PlayPermission> grants = game->getPlayBook().all();
    const auto isForCard = [&](const serverrules::PlayPermission &p) {
        return p.cardPlayerId == ownerId && p.zone == startZone->getName() && p.cardId == card->getId();
    };
    QSet<int> groups;
    for (const serverrules::PlayPermission &p : grants) {
        if (isForCard(p) && p.limitGroup > 0) {
            groups.insert(p.limitGroup);
        }
    }
    for (const serverrules::PlayPermission &p : grants) {
        if (!isForCard(p) && !groups.contains(p.limitGroup)) {
            continue;
        }
        const Server_AbstractPlayer *holder = game->getPlayer(p.cardPlayerId);
        Server_CardZone *zone = holder ? holder->getZones().value(p.zone) : nullptr;
        Server_Card *granted = zone ? zone->getCard(p.cardId) : nullptr;
        if (granted) {
            cast->grants.append({p, granted, granted->getZoneChanges()});
        }
    }
    for (const EffectStatic &entry : game->getEffectStatics()) {
        const auto holdsCard = [&](const QList<RememberedObject> &list) {
            return std::any_of(list.begin(), list.end(), [&](const RememberedObject &object) {
                const bool same = object.serial != 0 ? object.serial == card->getSerial() : object.card == card;
                return same && object.cardId == card->getId() && object.zone == startZone->getName();
            });
        };
        if (holdsCard(entry.remembered) || holdsCard(entry.imprinted)) { // CE5: the imprinted set too
            cast->effects.append(entry);
        }
    }

    const CrossOwnerMoves cross(this);
    const Response::ResponseCode response =
        mutators::moveCard(this, ges, startZone, {&toMove}, targetZone, cmd.x(), cmd.y(), true, false, false);
    if (response != Response::RespOk || card->getZone() != targetZone) {
        return response;
    }
    cast->zoneChanges = card->getZoneChanges();
    borrowedCasts.removeIf([](const QSharedPointer<BorrowedCast> &old) {
        const auto *played = qobject_cast<const Server_Card *>(old->card.data());
        return !played || played->getZoneChanges() != old->zoneChanges;
    });
    if (targetZone->getName() != ZoneNames::STACK) {
        // A land: counted like one played from the player's own zones (beginManualPlay skips other players' cards).
        cast->land = true;
        cast->landPlaysBefore = game->getTurnHistory()->landPlays.value(playerId, 0);
        serverrules::PlayCheck check;
        check.relevant = true;
        check.permittedCardIds = {card->getId()};
        check.startZone = startZone->getName();
        serverrules::finishManualPlay(game, playerId, check, ges);
    }
    borrowedCasts.append(cast);
    return response;
}

QSharedPointer<BorrowedCast> Server_AbstractPlayer::borrowedCastTakenBackBy(const Command_MoveCard &cmd,
                                                                            Server_CardZone *startZone,
                                                                            const Server_CardZone *targetZone) const
{
    if (!targetZone || startZone->getPlayer() != this ||
        (startZone->getName() != ZoneNames::STACK && startZone->getName() != ZoneNames::TABLE) ||
        cmd.cards_to_move().card_size() != 1 || cmd.cards_to_move().card(0).face_down() ||
        targetZone->getPlayer()->getConceded()) {
        return {};
    }
    const bool fromTable = startZone->getName() == ZoneNames::TABLE;
    const Server_Card *card = startZone->getCard(cmd.cards_to_move().card(0).card_id());
    // This turn: a spell still on the stack, or a land still on the battlefield, as the object that was played.
    for (const QSharedPointer<BorrowedCast> &cast : borrowedCasts) {
        if (card && cast->card == card && cast->land == fromTable && cast->zoneChanges == card->getZoneChanges() &&
            cast->zone == targetZone && cast->epoch == game->getTurnHistoryEpoch()) {
            return cast;
        }
    }
    return {};
}

Response::ResponseCode Server_AbstractPlayer::takeBackBorrowedCast(const QSharedPointer<BorrowedCast> &cast,
                                                                   Server_CardZone *startZone,
                                                                   Server_CardZone *targetZone,
                                                                   GameEventStorage &ges)
{
    auto *card = qobject_cast<Server_Card *>(cast->card.data());
    const int spellIdBefore = card->getId();
    const auto history = game->getTurnHistory();
    bool recorded = false;
    if (!cast->land) {
        // The cast leaves this turn's history with it, when it is the newest entry; a later cast (its storm count was
        // read from this one) makes an exact take-back impossible, so it is refused before anything changes.
        const int castsNow = int(history->casts.size());
        recorded = castsNow == cast->castsBefore + 1 && !history->castsTruncated;
        if (castsNow != cast->castsBefore && (!recorded || history->casts.last().casterId != playerId)) {
            return Response::RespContextError;
        }
    }
    // A land play is taken back only while nothing came of it: it is the player's latest land play (so the count stays
    // exact), it is untapped with no counters or attachments, no mana was made and nothing has resolved since (an
    // untap by hand does not hide the mana), and the stack is as it was (the triggers it offered are declined).
    // Otherwise it stays manual.
    if (cast->land &&
        (history->landPlays.value(playerId, 0) != cast->landPlaysBefore + 1 || card->getTapped() ||
         !card->getCounters().isEmpty() || !card->getAttachedCards().isEmpty() ||
         game->getResolvesRecorded() != cast->resolvesBefore || getManaActionsRecorded() != cast->manaActionsBefore ||
         game->stack().getStackOrder() != cast->stackBefore)) {
        return Response::RespContextError;
    }
    auto *payer = qobject_cast<Server_Player *>(this);
    if (!cast->land && payer && payer->lastPaymentIsFor(card->getId())) {
        if (!payer->undoLastPaymentFor(card->getId(), ges)) {
            return Response::RespContextError;
        }
    } else if (!card->getManaSpent().isEmpty()) {
        // Paid for (a zero cost too records its payment), but another payment came after it: that one is undone first.
        return Response::RespContextError;
    }

    CardToMove toMove;
    toMove.set_card_id(card->getId());
    toMove.set_face_down(cast->faceDown);
    const int position = qMin(cast->position, int(targetZone->getCards().size()));
    const CrossOwnerMoves cross(this);
    const Response::ResponseCode response =
        mutators::moveCard(this, ges, startZone, {&toMove}, targetZone, position, 0, true, false, false);
    if (response != Response::RespOk || card->getZone() != targetZone) {
        return response;
    }
    borrowedCasts.removeOne(cast);
    if (cast->land) {
        game->forgetLandPlayed(playerId);
    } else {
        serverrules::unbindForgetOnCast(game, card); // CS6: the cast is forgotten, so the effects it bound wait again
        if (recorded) {
            game->forgetLastCast(playerId);
        }
        // Triggers the cast set off are withdrawn with it (the card's new id was the spell's id when they were
        // offered).
        effectsupport::withdrawOffers(game, game->takeCastOffers(playerId, spellIdBefore), ges);
    }

    // The card is back as the object it was: only its id is new.
    // Live-limit offers are derived from the board and not stored among cast->grants: give back their slot too.
    game->getPlayBook().giveBackLimit(card);
    for (const BorrowedCast::Grant &grant : cast->grants) {
        const auto *granted = qobject_cast<const Server_Card *>(grant.card.data());
        if (granted != card && (!granted || granted->getZoneChanges() != grant.zoneChanges)) {
            continue; // a card sharing the limit that has moved since
        }
        serverrules::PlayPermission permission = grant.permission;
        permission.cardId = granted->getId();
        permission.cardZoneChanges = granted->getZoneChanges();
        game->getPlayBook().giveBackLimit(granted); // the cast is taken back: its limit slot too
        game->getPlayBook().add(permission);
    }
    for (EffectStatic entry : cast->effects) {
        int index = int(game->getEffectStatics().size());
        for (int i = 0; i < game->getEffectStatics().size(); ++i) {
            if (game->getEffectStatics().at(i).id == entry.id) {
                // Still there, without the card or with the id it had.
                QList<RememberedObject> remembered = game->getEffectStatics().at(i).remembered;
                QList<RememberedObject> imprinted = game->getEffectStatics().at(i).imprinted;
                remembered.removeIf([&](const RememberedObject &object) {
                    return object.serial != 0 ? object.serial == card->getSerial() : object.card == card;
                });
                imprinted.removeIf([&](const RememberedObject &object) {
                    return object.serial != 0 ? object.serial == card->getSerial() : object.card == card;
                });
                for (const RememberedObject &object : entry.remembered) {
                    if (object.serial != 0 ? object.serial == card->getSerial() : object.card == card) {
                        remembered.append(object);
                    }
                }
                for (const RememberedObject &object : entry.imprinted) {
                    if (object.serial != 0 ? object.serial == card->getSerial() : object.card == card) {
                        imprinted.append(object);
                    }
                }
                entry = game->getEffectStatics().at(i);
                entry.remembered = remembered;
                entry.imprinted = imprinted;
                game->removeEffectStaticById(entry.id);
                index = i;
                break;
            }
        }
        for (QList<RememberedObject> *list : {&entry.remembered, &entry.imprinted}) {
            for (RememberedObject &object : *list) {
                if ((object.serial != 0 ? object.serial == card->getSerial() : object.card == card) &&
                    object.cardId == cast->cardIdBefore) {
                    object.cardId = card->getId();
                    object.zoneChanges = object.zoneChanges < 0 ? -1 : card->getZoneChanges();
                }
            }
        }
        game->insertEffectStaticAt(index, entry);
    }
    return response;
}

Response::ResponseCode
Server_AbstractPlayer::cmdMoveCard(const Command_MoveCard &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    const serverrules::ForgetOnCastSweep sweepSpentBindings(game); // CS6: a spell moved off the stack by hand is spent
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_AbstractPlayer *startPlayer = game->getPlayer(cmd.has_start_player_id() ? cmd.start_player_id() : playerId);
    if (!startPlayer) {
        return Response::RespNameNotFound;
    }
    Server_CardZone *startZone = startPlayer->getZones().value(nameFromStdString(cmd.start_zone()));
    if (!startZone) {
        return Response::RespNameNotFound;
    }

    // CAST-OTHERS: playing another player's card by permission, or taking that cast back. All else is judged as always.
    if (const Server_AbstractPlayer *receiver = game->getPlayer(cmd.target_player_id()); receiver && !isJudge()) {
        Server_CardZone *receivingZone = receiver->getZones().value(nameFromStdString(cmd.target_zone()));
        if (receivingZone && isPermittedPlay(cmd, startZone, receivingZone)) {
            return playBorrowedCard(cmd, startZone, receivingZone, ges);
        }
        if (const auto cast = borrowedCastTakenBackBy(cmd, startZone, receivingZone)) {
            return takeBackBorrowedCast(cast, startZone, receivingZone, ges);
        }
    }

    if ((startPlayer != this) && (!startZone->getPlayersWithWritePermission().contains(playerId)) && !isJudge()) {
        return Response::RespContextError;
    }

    Server_AbstractPlayer *targetPlayer = game->getPlayer(cmd.target_player_id());
    if (!targetPlayer) {
        return Response::RespNameNotFound;
    }
    Server_CardZone *targetZone = targetPlayer->getZones().value(nameFromStdString(cmd.target_zone()));
    if (!targetZone) {
        return Response::RespNameNotFound;
    }

    if ((startPlayer != this) && (targetPlayer != this) && !isJudge()) {
        return Response::RespContextError;
    }

    QList<const CardToMove *> cardsToMove;
    for (int i = 0; i < cmd.cards_to_move().card_size(); ++i) {
        cardsToMove.append(&cmd.cards_to_move().card(i));
    }

    // An offered trigger or ability that remembers, taken off the stack by hand: a player did it by hand (or skipped
    // it), so what its permanent remembers is unknown from now on, never empty. Declining an optional one is not that.
    QHash<int, QList<QPointer<Server_Card>>> memoryKeepers;
    if (startZone->getName() == ZoneNames::STACK && game->getRoom()) {
        const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
        for (const CardToMove *move : cardsToMove) {
            if (const Server_Card *offer = library ? startZone->getCard(move->card_id()) : nullptr) {
                memoryKeepers.insert(offer->getId(), serverrules::memoryKeepersOf(game, *library, offer, {}, true));
            }
        }
    }
    const auto noteTakenOffByHand = qScopeGuard([this, startZone, targetZone, &memoryKeepers] {
        for (auto it = memoryKeepers.cbegin(); it != memoryKeepers.cend(); ++it) {
            if (startZone->getCard(it.key()) || targetZone->getName() == ZoneNames::STACK) {
                continue; // still on a stack: nothing was done yet
            }
            for (const QPointer<Server_Card> &keeper : it.value()) {
                if (keeper) {
                    keeper->markRememberedMissed();
                    serverrules::invalidateActiveEvalCache(game);
                }
            }
        }
    });

    // B6: dragging a card with madness from your hand to your graveyard is a discard (CR 702.35a): it is exiled
    // instead, noted as discarded, and its owner is asked whether to cast it. Other manual moves are untouched.
    if (game->getAutomateCardEffects() && startPlayer == this && targetPlayer == this &&
        startZone->getName() == ZoneNames::HAND && targetZone->getName() == ZoneNames::GRAVE) {
        auto *self = qobject_cast<Server_Player *>(this);
        Server_CardZone *exileZone = zones.value(ZoneNames::EXILE);
        const rules::CardScriptLibrary *library =
            game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
        const PendingResolve *open = game->getPendingResolve();
        if (self && exileZone && library && (!open || open->madness)) {
            QList<const CardToMove *> madnessMoves;
            QList<const CardToMove *> plainMoves;
            for (const CardToMove *move : cardsToMove) {
                const Server_Card *card = startZone->getCard(move->card_id());
                bool toMadness = false;
                if (card && !card->isOfferedTrigger()) {
                    const effectsupport::MoveVerdict verdict =
                        effectsupport::moveVerdict(*library, serverrules::livePlayers(game), card, self, self,
                                                   QStringLiteral("Hand"), QStringLiteral("Graveyard"));
                    toMadness = effectsupport::madnessExile(verdict, card);
                }
                (toMadness ? madnessMoves : plainMoves).append(move);
            }
            if (!madnessMoves.isEmpty()) {
                Response::ResponseCode result = Response::RespOk;
                if (!plainMoves.isEmpty()) {
                    result = mutators::moveCard(this, ges, startZone, plainMoves, targetZone, cmd.x(), cmd.y(), true,
                                                false, cmd.is_reversed());
                }
                QList<int> ids;
                for (const CardToMove *move : madnessMoves) {
                    ids.append(move->card_id());
                }
                const Response::ResponseCode madnessResult =
                    mutators::moveCard(this, ges, startZone, madnessMoves, exileZone, 0, 0);
                for (const int id : ids) {
                    if (Server_Card *gone = exileZone->getCard(id)) {
                        gone->setMadness(Server_Card::MadnessPending);
                        self->queueMadness(id);
                        game->noteDiscard(gone, playerId);
                    }
                }
                self->askNextMadness(ges);
                return result != Response::RespOk ? result : madnessResult;
            }
        }
    }

    // S2a1: a Moved replacement that sends the card to another zone applies to a move made by hand too (a card that
    // would die shuffled into its library, a resolving spell exiled instead of the graveyard, and the like). Only an
    // unambiguous redirect changes the move; a move the server can't judge goes ahead exactly as before.
    if (game->getAutomateCardEffects() && startPlayer == this && targetPlayer == this) {
        auto *self = qobject_cast<Server_Player *>(this);
        const rules::CardScriptLibrary *library =
            game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
        if (self && library) {
            const QString from = effectsupport::forgeZone(startZone->getName());
            const QString to = effectsupport::forgeZone(targetZone->getName());
            QMap<QPair<QString, int>, QList<const CardToMove *>> redirects; // (zone, position) -> cards
            QList<const CardToMove *> plainMoves;
            bool shuffle = false;
            QList<std::shared_ptr<PlannedEffect>> followUpEffects;
            const effectsupport::MoveFollowUpPlanner planFollowUp = [&](const effectsupport::MoveFollowUp &body) {
                return effecthandlers::planMoveBodyFollowUp(game, *library, serverrules::livePlayers(game), {}, body,
                                                            self, self, followUpEffects);
            };
            for (const CardToMove *move : cardsToMove) {
                const Server_Card *card = startZone->getCard(move->card_id());
                effectsupport::MoveVerdict verdict;
                if (card && !card->isOfferedTrigger() && !card->getFaceDown() && !from.isEmpty() && !to.isEmpty()) {
                    verdict =
                        effectsupport::moveVerdict(*library, serverrules::livePlayers(game), card, self, self, from, to,
                                                   effectsupport::DiscardCause::Unknown, false, planFollowUp);
                }
                const bool redirected =
                    verdict.redirector && !verdict.blocker && !verdict.madness && zones.value(verdict.zone) &&
                    (verdict.zone != targetZone->getName() || verdict.zone == QLatin1String(ZoneNames::DECK));
                if (redirected) {
                    redirects[{verdict.zone,
                               verdict.zone == QLatin1String(ZoneNames::DECK) ? verdict.libraryPosition : 0}]
                        .append(move);
                    shuffle = shuffle || verdict.shuffle;
                } else {
                    plainMoves.append(move);
                }
            }
            if (!redirects.isEmpty()) {
                Response::ResponseCode result = Response::RespOk;
                if (!plainMoves.isEmpty()) {
                    result = mutators::moveCard(this, ges, startZone, plainMoves, targetZone, cmd.x(), cmd.y(), true,
                                                false, cmd.is_reversed());
                }
                for (auto it = redirects.cbegin(); it != redirects.cend(); ++it) {
                    Server_CardZone *dest = zones.value(it.key().first);
                    if (!dest) {
                        continue;
                    }
                    const Response::ResponseCode moved =
                        mutators::moveCard(this, ges, startZone, it.value(), dest, it.key().second, 0);
                    if (result == Response::RespOk) {
                        result = moved;
                    }
                }
                if (shuffle) {
                    Command_Shuffle shuffleCmd;
                    shuffleCmd.set_zone_name(ZoneNames::DECK);
                    ResponseContainer rc(0);
                    self->cmdShuffle(shuffleCmd, rc, ges);
                }
                // A manual move has no undo of its own, so the follow-up links run and their undo steps are dropped.
                for (const auto &effect : followUpEffects) {
                    QList<ResolveUndoStep> scratch;
                    effect->execute(ges, scratch);
                    effect->finish();
                }
                return result;
            }
        }
    }

    return mutators::moveCard(this, ges, startZone, cardsToMove, targetZone, cmd.x(), cmd.y(), true, false,
                              cmd.is_reversed());
}

Response::ResponseCode
Server_AbstractPlayer::cmdFlipCard(const Command_FlipCard &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone()));
    if (!zone) {
        return Response::RespNameNotFound;
    }
    if (!zone->hasCoords()) {
        return Response::RespContextError;
    }

    Server_Card *card = zone->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }

    const bool faceDown = cmd.face_down();
    if (faceDown == card->getFaceDown()) {
        return Response::RespContextError;
    }

    // Turning up on the table with automation on: a `Event$ TurnFaceUp | Layer$ CantHappen` line keeps a matching
    // permanent face down (Karlov Watchdog, Unable to Scream) and a PutCounter line gives it counters. A paid flip is
    // judged by Server_Player::cmdFlipCard before it pays, so only a plain flip is judged again here; every check comes
    // before any change, so a refusal changes nothing.
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    auto *controller = qobject_cast<Server_Player *>(zone->getPlayer());
    QList<std::pair<QString, int>> turnUpCounters;
    lastFlipCounters.clear();
    if (!faceDown && zone->getName() == ZoneNames::TABLE && game->getAutomateCardEffects() && library && controller) {
        if (!cmd.pay_cost() && !effectsupport::turnFaceUpRefusal(game, *library, card, controller).isEmpty()) {
            return Response::RespContextError;
        }
        if (const auto counters = effectsupport::turnFaceUpCounters(game, *library, card, controller)) {
            turnUpCounters = *counters;
        }
    }

    card->setFaceDown(faceDown);
    if (!faceDown) {
        card->setPtOverride(false);
    }
    card->setManualPtDelta(0, 0); // #1212: a hand adjustment belonged to the face that was showing
    if (faceDown && card->isTempCopy()) {
        // T8-511: a copy made as it turned up (Duration$ UntilFacedown) ends when the permanent is turned face down.
        serverrules::DurationMoment faceDownMoment;
        faceDownMoment.kind = serverrules::DurationMoment::FaceDown;
        faceDownMoment.subject = card;
        game->sweepDurations(faceDownMoment, ges);
    }

    // Automated card effects: turning a face-down permanent on a battlefield face up (special action, no stack).
    const bool turnedUp = !faceDown && zone->getName() == ZoneNames::TABLE && game->getAutomateCardEffects();
    if (!faceDown && zone->getName() == ZoneNames::TABLE) {
        QList<EndOfTurnBuff> ended;
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.whileFaceDown && buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
                ended.append(buff);
            }
        }
        if (!ended.isEmpty()) {
            game->buffs().removeEotBuffs(ended);
        }
    }
    Event_FlipCard event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    if (!faceDown) {
        event.set_card_name(serverrules::publicIdentityOf(card).name.toStdString());
        event.set_card_provider_id(card->getProviderId().toStdString());
        if (!card->getFoil().isEmpty()) {
            event.set_card_foil(card->getFoil().toStdString());
        }
    }
    event.set_face_down(faceDown);
    ges.enqueueGameEvent(event, playerId);
    if (!faceDown && !card->getActiveFace().isEmpty()) {
        // The face was kept while the card was face down, but nobody was told; now it is public.
        setCardAttrHelper(ges, playerId, zone->getName(), card->getId(), AttrActiveFace, card->getActiveFace());
    }

    QString ptString = nameFromStdString(cmd.pt());
    if (!ptString.isEmpty() && !faceDown) {
        setCardAttrHelper(ges, playerId, zone->getName(), card->getId(), AttrPT, ptString);
        card->setBasePT(ptString); // see onCardBeingMoved
    }
    if (turnedUp) {
        // The counters are on the permanent before the TurnFaceUp triggers see it (they replace the turn-up itself).
        if (!turnUpCounters.isEmpty()) {
            lastFlipCounters = effectsupport::applyTurnFaceUpCounters(ges, controller, zone, card, turnUpCounters);
        }
        // T8-511: a choice the card asks as it turns up is answered first; the queue offers the TurnFaceUp event
        // once the answer is settled (a declined or timed-out question still turned it up).
        if (game->getEnterPrompts().holdTurnUp(game, card, cmd.pay_cost())) {
            game->openDeferredEnterPrompt(ges);
        } else {
            // A paid flip (the morph or disguise special action) is its controller's own doing (ValidCause$); a
            // plain flip does not say who turned it up, so no cause is given.
            game->noteCardEvent(rules::TriggerSpec::Event::TurnFaceUp, card, cmd.pay_cost() ? getPlayerId() : -1);
        }
    }

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdAttachCard(const Command_AttachCard &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_CardZone *startzone = zones.value(nameFromStdString(cmd.start_zone()));
    if (!startzone) {
        return Response::RespNameNotFound;
    }

    Server_Card *card = startzone->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }

    Server_AbstractPlayer *targetPlayer = nullptr;
    Server_CardZone *targetzone = nullptr;
    Server_Card *targetCard = nullptr;

    if (cmd.has_target_player_id()) {
        targetPlayer = game->getPlayer(cmd.target_player_id());
        if (!targetPlayer) {
            return Response::RespNameNotFound;
        }
    } else if (!card->getParentCard()) {
        return Response::RespContextError;
    }
    if (targetPlayer) {
        targetzone = targetPlayer->getZones().value(nameFromStdString(cmd.target_zone()));
    }
    if (targetzone) {
        // This is currently enough to make sure cards don't get attached to a card that is not on the table.
        // Possibly a flag will have to be introduced for this sometime.
        if (!targetzone->hasCoords()) {
            return Response::RespContextError;
        }
        if (cmd.has_target_card_id()) {
            targetCard = targetzone->getCard(cmd.target_card_id());
        }
        if (targetCard) {
            if (targetCard->getParentCard()) {
                return Response::RespContextError;
            }
        } else {
            return Response::RespNameNotFound;
        }
    }

    // prevent attaching from non-table zones
    // (attaching from non-table zones is handled client-side by moving the card to table zone first)
    if (!startzone->hasCoords()) {
        return Response::RespContextError;
    }

    for (auto *player : game->getPlayers()) {
        QList<Server_Arrow *> _arrows = player->getArrows().values();
        QList<Server_Arrow *> toDelete;
        for (auto a : _arrows) {
            auto *tCard = qobject_cast<Server_Card *>(a->getTargetItem());
            if ((tCard == card) || (a->getStartCard() == card)) {
                toDelete.append(a);
            }
        }
        for (auto &i : toDelete) {
            Event_DeleteArrow event;
            event.set_arrow_id(i->getId());
            ges.enqueueGameEvent(event, player->getPlayerId());
            player->deleteArrow(i->getId());
        }
    }

    if (targetCard) {
        // Unattach all cards attached to the card being attached.
        // Make a copy of the list because its contents change during the loop otherwise.
        QList<Server_Card *> attachedList = card->getAttachedCards();
        for (const auto &i : attachedList) {
            i->getZone()->getPlayer()->unattachCard(ges, i);
        }

        const bool becomingAttached = card->getParentCard() != targetCard;
        card->setParentCard(targetCard);
        if (becomingAttached) {
            // GRAVE-HOST: attached to a real host now, no longer to a card in a graveyard (CR 704.5m).
            card->setEnchantedGraveHost(-1, -1, -1, 0);
        }
        if (becomingAttached && startzone->getName() == ZoneNames::TABLE) {
            card->setTimestamp(game->nextTimestamp());
        }
        const int oldX = card->getX();
        card->setCoords(-1, card->getY());
        startzone->updateCardCoordinates(card, oldX, card->getY());
        if (becomingAttached) {
            noteAttachedEvent(game, card, targetCard);
        }

        if (targetzone->isColumnStacked(targetCard->getX(), targetCard->getY())) {
            auto *cardToMove = new CardToMove;
            cardToMove->set_card_id(targetCard->getId());
            targetPlayer->moveCard(ges, targetzone, QList<const CardToMove *>() << cardToMove, targetzone,
                                   targetzone->getFreeGridColumn(-2, targetCard->getY(), targetCard->getName(), false),
                                   targetCard->getY(), targetCard->getFaceDown());
            delete cardToMove;
        }

        ges.enqueueGameEvent(makeAttachCardEvent(card, targetCard), playerId);

        startzone->fixFreeSpaces(ges);
    } else {
        unattachCard(ges, card);
    }

    return Response::RespOk;
}

Server_Card *Server_AbstractPlayer::createTokenCard(Server_CardZone *zone,
                                                    const TokenCardRef &cardRef,
                                                    int xCoord,
                                                    int yCoord,
                                                    const QString &annotation,
                                                    bool destroyOnZoneChange,
                                                    GameEventStorage &ges,
                                                    bool faceDown,
                                                    const QString &color,
                                                    const QString &pt,
                                                    const AbilityTokenMark &mark,
                                                    bool manualToken,
                                                    const std::function<void(Server_Card *)> &beforeInsert)
{
    if (!faceDown && !manualToken && zone->getName() == ZoneNames::TABLE &&
        EnterBatch::refuseUnhonourableTokenEntry(game, this, nullptr, cardRef.name, cardRef.tokenScript, ges)) {
        return nullptr;
    }
    int tokenId = -1;
    if (nextTokenId >= 0) {
        bool taken = false;
        for (const Server_CardZone *z : zones) {
            for (const Server_Card *c : z->getCards()) {
                taken = taken || c->getId() == nextTokenId;
            }
        }
        tokenId = taken ? -1 : nextTokenId;
        nextTokenId = -1;
    }
    if (tokenId < 0 && !releasedTokenIds.isEmpty()) {
        // The redo of an undone action: a token comes back under the id the undone one had, whichever link makes it.
        const int candidate = releasedTokenIds.takeFirst();
        bool taken = candidate >= nextCardId;
        for (const Server_CardZone *z : zones) {
            for (const Server_Card *c : z->getCards()) {
                taken = taken || c->getId() == candidate;
            }
        }
        tokenId = taken ? -1 : candidate;
    }
    auto *card = new Server_Card(CardRef{cardRef.name, cardRef.providerId}, tokenId >= 0 ? tokenId : newCardId(),
                                 xCoord, yCoord);
    // OWNED-BY: a token is owned by the player who creates it (CR 111.2), even when it enters under someone else's
    // control (the zone then belongs to that other player, so the creator is read from this player, not the zone).
    card->setOwnerPlayerId(getPlayerId());
    card->moveToThread(thread());
    // Marked before the create event goes out, so clients see an ability and not a copy of its source.
    if (mark.abilityIndex >= 0) {
        card->setOfferedAbility(mark.abilityIndex, mark.source);
        card->setOriginalHost(mark.originalHost); // R6a: `OriginalHost` of a granted ability
    } else if (mark.triggerIndex >= 0) {
        card->setOfferedTrigger(mark.triggerIndex, mark.source);
    }
    if (mark.abilityIndex >= 0 || mark.triggerIndex >= 0) {
        if (mark.sourceZoneChanges != -2) {
            card->setOfferedSourceZoneChanges(mark.sourceZoneChanges);
        }
        if (mark.sourceSerial != 0) {
            card->setOfferedSourceSerial(mark.sourceSerial);
        }
        // CR 113.7a: "can't be copied" is read now, while the source is still the card that made the ability.
        if (const rules::CardScriptLibrary *library =
                game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr) {
            serverrules::latchOfferedCantCopy(*library, card);
        }
    }
    // Client should already prevent face-down tokens from having attributes; this just an extra server-side check
    if (!faceDown) {
        card->setColor(color);
        card->setPT(pt);
        card->setBasePT(card->getPT()); // a token has no script, so the client's P/T is its base
    }
    card->setAnnotation(annotation);
    card->setDestroyOnZoneChange(destroyOnZoneChange);
    card->setFaceDown(faceDown);
    if (!faceDown && !cardRef.tokenScript.isEmpty()) {
        // Set before the create event goes out, so the clients learn which token this is.
        card->setTokenScript(cardRef.tokenScript);
        QString types = cardRef.types;
        if (types.isEmpty()) {
            const rules::CardScriptLibrary *library =
                game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
            if (const auto script = library ? library->findToken(cardRef.tokenScript) : nullptr) {
                types = script->faces[0].types;
            }
        }
        card->setTokenTypes(types);
    }
    if (beforeInsert) {
        beforeInsert(card);
    }
    if (zone->hasCoords() && xCoord == -1) {
        xCoord = qMax(0, serverrules::autoGridColumn(game, zone, card, yCoord, faceDown, false));
        card->setCoords(xCoord, yCoord);
    }
    game->noteCardEntered(card, QString()); // THIS-TURN-ENTERED: a token comes from no zone
    if (zone->getName() == ZoneNames::TABLE) {
        card->setTimestamp(game->nextTimestamp());
        card->setControlStamp(game->nextTimestamp()); // ECHO
    }
    zone->insertCard(card, xCoord, yCoord);
    game->noteTokenCreated(card, zone->getName(), zone->getPlayer()->getPlayerId());
    sendCreateTokenEvents(zone, card, xCoord, yCoord, ges);
    if (zone->getName() == ZoneNames::TABLE) {
        setCardAttrHelper(ges, zone->getPlayer()->getPlayerId(), zone->getName(), card->getId(), AttrSummoningSick,
                          "1");
    }
    return card;
}

Response::ResponseCode
Server_AbstractPlayer::cmdCreateToken(const Command_CreateToken &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone()));
    if (!zone) {
        return Response::RespNameNotFound;
    }

    // COUNT: one command may make several plain tokens; ATTACH_TO/TRANSFORM_INTO still handle exactly one card.
    const int count = qBound(1, cmd.count(), effectsupport::MAX_TOKENS_PER_RESOLVE);
    int xCoord = cmd.x();
    int yCoord = cmd.y();

    Server_Card *targetCard = nullptr;
    Server_CardZone *targetZone = nullptr;
    if (cmd.has_target_card_id()) {
        targetZone = zones.value(nameFromStdString(cmd.target_zone()));
        if (targetZone) {
            targetCard = targetZone->getCard(cmd.target_card_id());
            if (targetCard && count > 1 &&
                (cmd.target_mode() == Command_CreateToken::ATTACH_TO ||
                 cmd.target_mode() == Command_CreateToken::TRANSFORM_INTO)) {
                return Response::RespFunctionNotAllowed;
            }
            if (targetCard && cmd.target_mode() == Command_CreateToken::TRANSFORM_INTO && zone->hasCoords() &&
                zone == targetZone) {
                xCoord = targetCard->getX();
                yCoord = targetCard->getY();
            }
        }
    }

    QString cardName = nameFromStdString(cmd.card_name());
    const QString cardProviderId = nameFromStdString(cmd.card_provider_id());
    QString cardColor = nameFromStdString(cmd.color());
    QString cardPt = nameFromStdString(cmd.pt());
    QString cardAnnotation = nameFromStdString(cmd.annotation());
    // TOKEN-IDENTITY: a token_script the library has says which token this is, so it takes the place of the name
    // match below. An unknown script, a face-down token and a transform are made as if the field were absent.
    const bool isTransformInto = targetCard && cmd.target_mode() == Command_CreateToken::TRANSFORM_INTO;
    const rules::CardScriptLibrary *library =
        game->getRoom() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    QString scriptKey;
    QString scriptTypes;
    if (cmd.has_token_script() && !cmd.face_down() && !isTransformInto && library) {
        const QString key = nameFromStdString(cmd.token_script());
        if (const auto script = library->findToken(key)) {
            const rules::TokenAppearance look = rules::tokenAppearance(script->faces[0]);
            scriptKey = key;
            scriptTypes = look.types;
            cardName = look.name;
            cardColor = look.color;
            cardPt = look.pt;
            cardAnnotation = look.annotation;
        }
    }
    QStringList manualTypes;
    if (!cmd.face_down() && !isTransformInto && scriptKey.isEmpty()) {
        // Matched before the token exists, so its create event already names the script.
        const QStringList explicitTypes =
            cmd.has_types() ? rules::parseTypeLine(nameFromStdString(cmd.types())) : QStringList();
        if (!explicitTypes.isEmpty()) {
            const rules::CardScriptLibrary::ManualTokenMatch match =
                library ? library->matchManualToken(cardName, cardColor, cardPt, explicitTypes)
                        : rules::CardScriptLibrary::ManualTokenMatch{};
            if (!match.scriptKey.isEmpty()) {
                scriptKey = match.scriptKey;
            } else {
                manualTypes = explicitTypes;
            }
        } else if (library) {
            bool realCardTakesPrecedence = false;
            if (const auto realCard = library->find(cardName); realCard && realCard.face >= 0) {
                const rules::CardFace &face = realCard.script->faces[realCard.face];
                static const QSet<QString> permanentTypes = {
                    QStringLiteral("Artifact"),    QStringLiteral("Battle"), QStringLiteral("Creature"),
                    QStringLiteral("Enchantment"), QStringLiteral("Land"),   QStringLiteral("Planeswalker"),
                };
                const QStringList faceTypes = face.types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                const bool isPermanent = std::any_of(faceTypes.cbegin(), faceTypes.cend(),
                                                     [](const QString &type) { return permanentTypes.contains(type); });
                const QString typedPt = cardPt.simplified().remove(QLatin1Char(' '));
                const QString facePt = face.pt.simplified().remove(QLatin1Char(' '));
                const bool ptMatches = (typedPt.isEmpty() && facePt.isEmpty()) ||
                                       (!typedPt.isEmpty() && typedPt.compare(facePt, Qt::CaseInsensitive) == 0);
                realCardTakesPrecedence = isPermanent && ptMatches;
            }
            if (!realCardTakesPrecedence) {
                const rules::CardScriptLibrary::ManualTokenMatch match =
                    library->matchManualToken(cardName, cardColor, cardPt);
                if (!match.scriptKey.isEmpty()) {
                    scriptKey = match.scriptKey;
                } else if (!match.agreedTypes.isEmpty()) {
                    manualTypes = match.agreedTypes;
                }
            }
        }
    }

    // A hand-made token that is a card with an "enters under an opponent's control" line is refused before anything
    // changes (no target is replaced, no token exists); with automation off the players make it by hand.
    if (!cmd.face_down() && zone->getName() == ZoneNames::TABLE && manualTypes.isEmpty() &&
        EnterBatch::refuseUnhonourableTokenEntry(game, this, nullptr, cardName, scriptKey, ges)) {
        return Response::RespOk;
    }

    // The target of a transform into is removed only after the refusal above, so a refused command changes nothing.
    if (targetCard && targetZone && cmd.target_mode() == Command_CreateToken::TRANSFORM_INTO) {
        if (targetCard->getParentCard()) {
            ges.enqueueGameEvent(makeAttachCardEvent(targetCard), playerId);
        }

        for (Server_Card *attachedCard : targetCard->getAttachedCards()) {
            ges.enqueueGameEvent(makeAttachCardEvent(attachedCard),
                                 attachedCard->getZone()->getPlayer()->getPlayerId());
        }

        targetZone->removeCard(targetCard);

        Event_DestroyCard event;
        event.set_zone_name(targetZone->getName().toStdString());
        event.set_card_id(static_cast<::google::protobuf::uint32>(cmd.target_card_id()));
        ges.enqueueGameEvent(event, playerId);
    }

    // Each token is made in turn, so getFreeGridColumn sees the earlier ones and gives every token its own slot; each
    // gets its own create events and enters triggers, and the whole command stays one undo step.
    const int baseX = xCoord;
    const int baseY = yCoord;
    Server_Card *card = nullptr;
    for (int made = 0; made < count; ++made) {
        int tokenX = baseX;
        int tokenY = baseY;
        if (zone->hasCoords() && tokenX >= 0) {
            bool dontStackSameName = cmd.face_down();
            tokenX = zone->getFreeGridColumn(tokenX, tokenY, cardName, dontStackSameName);
        }
        if (!zone->hasCoords() && tokenX < 0) {
            tokenX = 0;
        }
        if (tokenY < 0) {
            tokenY = 0;
        }

        card = createTokenCard(zone, {cardName, cardProviderId, scriptKey, scriptTypes}, tokenX, tokenY, cardAnnotation,
                               cmd.destroy_on_zone_change(), ges, cmd.face_down(), cardColor, cardPt, nextTokenMark,
                               !manualTypes.isEmpty(), [&](Server_Card *c) {
                                   if (!manualTypes.isEmpty()) {
                                       c->setManualTypes(manualTypes);
                                   }
                               });
        nextTokenMark = AbilityTokenMark();
        if (!card) {
            return Response::RespOk;
        }

        // MANUAL-TOKEN-TRIGGERS: a token made by hand enters the battlefield like one an effect creates, so the command
        // handler offers the watchers' enters triggers (noteEntered does nothing when automation is off). A token that
        // replaces another card in place, an ability token on the stack and a face-down one are not noted.
        if (game->getAutomateCardEffects() && zone->getName() == ZoneNames::TABLE && !isTransformInto &&
            !cmd.face_down()) {
            game->noteEntered(card);
        }
    }

    // check if the token is a replacement for an existing card
    if (!targetCard) {
        return Response::RespOk;
    }

    switch (cmd.target_mode()) {
        case Command_CreateToken::ATTACH_TO: {
            Command_AttachCard cmd2;
            cmd2.set_start_zone(cmd.target_zone());
            cmd2.set_card_id(cmd.target_card_id());

            cmd2.set_target_player_id(zone->getPlayer()->getPlayerId());
            cmd2.set_target_zone(cmd.zone());
            cmd2.set_target_card_id(card->getId());

            return cmdAttachCard(cmd2, rc, ges);
        }

        case Command_CreateToken::TRANSFORM_INTO: {
            // Copy attributes that are not present in the CreateToken event
            Event_SetCardAttr event;
            event.set_zone_name(card->getZone()->getName().toStdString());
            event.set_card_id(card->getId());

            if (card->getTapped() != targetCard->getTapped()) {
                card->setAttribute(AttrTapped, QVariant(targetCard->getTapped()).toString(), &event);
                ges.enqueueGameEvent(event, playerId);
            }

            if (card->getAttacking() != targetCard->getAttacking()) {
                card->setAttribute(AttrAttacking, QVariant(targetCard->getAttacking()).toString(), &event);
                ges.enqueueGameEvent(event, playerId);
            }

            if (card->getFaceDown() != targetCard->getFaceDown()) {
                card->setAttribute(AttrFaceDown, QVariant(targetCard->getFaceDown()).toString(), &event);
                ges.enqueueGameEvent(event, playerId);
            }

            if (card->getDoesntUntap() != targetCard->getDoesntUntap()) {
                card->setAttribute(AttrDoesntUntap, QVariant(targetCard->getDoesntUntap()).toString(), &event);
                ges.enqueueGameEvent(event, playerId);
            }

            // The token replaces the card in place, so marked damage stays with it
            if (card->getDamage() != targetCard->getDamage()) {
                card->setAttribute(AttrDamage, QString::number(targetCard->getDamage()), &event);
                ges.enqueueGameEvent(event, playerId);
            }

            // Copy counters
            QMapIterator<int, int> i(targetCard->getCounters());
            while (i.hasNext()) {
                i.next();

                // Reuses each counter's id and type. A clone that already holds other named counters could end up with
                // different dynamic ids than the source, so ids are only guaranteed stable for undo, not for clones.
                mutators::setCardCounter(ges, playerId, card->getZone(), card, i.key(),
                                         targetCard->getCounterType(i.key()), i.value(), nullptr, false);
            }

            // Copy parent card
            if (Server_Card *parentCard = targetCard->getParentCard()) {
                targetCard->setParentCard(nullptr);
                card->setParentCard(parentCard);

                ges.enqueueGameEvent(makeAttachCardEvent(card, parentCard), playerId);
            }

            // Copy attachments
            while (!targetCard->getAttachedCards().isEmpty()) {
                Server_Card *attachedCard = targetCard->getAttachedCards().last();
                attachedCard->setParentCard(card);

                ges.enqueueGameEvent(makeAttachCardEvent(attachedCard, card),
                                     attachedCard->getZone()->getPlayer()->getPlayerId());
            }

            card->setTimestamp(targetCard->getTimestamp());

            // Copy Arrows
            for (auto *player : game->getPlayers().values()) {
                QList<int> changedArrowIds;
                for (Server_Arrow *arrow : player->getArrows()) {
                    bool sendGameEvent = false;
                    const auto *startCard = arrow->getStartCard();
                    if (startCard == targetCard) {
                        sendGameEvent = true;
                        arrow->setStartCard(card);
                        startCard = card;
                    }
                    const auto *targetItem = arrow->getTargetItem();
                    if (targetItem == targetCard) {
                        sendGameEvent = true;
                        arrow->setTargetItem(card);
                        targetItem = card;
                    }
                    if (sendGameEvent) {
                        const int oldId = arrow->getId();
                        changedArrowIds.append(oldId);

                        Event_DeleteArrow deleteEvent;
                        deleteEvent.set_arrow_id(oldId);
                        ges.enqueueGameEvent(deleteEvent, player->getPlayerId());

                        Event_CreateArrow createEvent;
                        ServerInfo_Arrow *arrowInfo = createEvent.mutable_arrow_info();
                        const int newId = game->generateArrowId();
                        arrow->setId(newId);
                        arrowInfo->set_id(newId);
                        arrowInfo->set_start_player_id(player->getPlayerId());
                        arrowInfo->set_start_zone(startCard->getZone()->getName().toStdString());
                        arrowInfo->set_start_card_id(startCard->getId());
                        const auto *arrowTargetPlayer = qobject_cast<const Server_AbstractPlayer *>(targetItem);
                        if (arrowTargetPlayer != nullptr) {
                            arrowInfo->set_target_player_id(arrowTargetPlayer->getPlayerId());
                        } else {
                            const auto *arrowTargetCard = qobject_cast<const Server_Card *>(targetItem);
                            arrowInfo->set_target_player_id(arrowTargetCard->getZone()->getPlayer()->getPlayerId());
                            arrowInfo->set_target_zone(arrowTargetCard->getZone()->getName().toStdString());
                            arrowInfo->set_target_card_id(arrowTargetCard->getId());
                        }
                        arrowInfo->mutable_arrow_color()->CopyFrom(arrow->getColor());
                        ges.enqueueGameEvent(createEvent, player->getPlayerId());
                    }
                }
                for (int id : changedArrowIds) {
                    player->updateArrowId(id);
                }
            }

            targetCard->resetState();
            // A token (or a card already holding a stash) is not stashed: it is retired through the registry, so a
            // held snapshot that names it parks it instead of writing to freed memory (#2149).
            if (Server_Card *replaced = card->setStashedCard(targetCard)) {
                SnapshotRegistry::retire(game, replaced);
            }
            break;
        }
    }

    return Response::RespOk;
}

/**
 * Creates and sends the events required to properly communicate the given token creation.
 * Primarily written to handle creating face-down tokens.
 */
void Server_AbstractPlayer::sendCreateTokenEvents(Server_CardZone *zone,
                                                  Server_Card *card,
                                                  int xCoord,
                                                  int yCoord,
                                                  GameEventStorage &ges)
{
    // Token is not face-down; things are easy
    if (!card->getFaceDown()) {
        const auto event = makeCreateTokenEvent(zone, card, xCoord, yCoord);
        if (card->isOfferedSourcePublic() || !Server_CardZone::mayKnowCard(card->getOfferedTriggerSource(), this)) {
            ges.enqueueGameEvent(event, playerId);
            return;
        }
        // Only this player may know which face-down card the ability came from. Another player who may know it (the
        // source's controller, when that is someone else) is told with the next full state.
        ges.enqueueGameEvent(event, playerId, GameEventStorageItem::SendToOthers, playerId);
        ges.enqueueGameEvent(makeCreateTokenEvent(zone, card, xCoord, yCoord, false, true), playerId,
                             GameEventStorageItem::SendToPrivate, playerId);
        return;
    }

    // Token is face-down. We have to send different info to each player
    auto eventOthers = makeCreateTokenEvent(zone, card, xCoord, yCoord, false);
    ges.enqueueGameEvent(eventOthers, playerId, GameEventStorageItem::SendToOthers, playerId);

    auto eventPrivate = makeCreateTokenEvent(zone, card, xCoord, yCoord, true);
    ges.enqueueGameEvent(eventPrivate, playerId, GameEventStorageItem::SendToPrivate, playerId);

    // Event_CreateToken didn't use to have face_down field; send attribute event afterward for backwards compatibility
    Event_SetCardAttr event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    event.set_attribute(AttrFaceDown);
    event.set_attr_value("1");
    ges.enqueueGameEvent(event, playerId);
}

Response::ResponseCode
Server_AbstractPlayer::cmdCreateArrow(const Command_CreateArrow &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    // Phases 0..10, and 11 for "until after the last one" (the client's end of the current phase group).
    constexpr int lastDeletionPhase = Server_Game::END_PHASE + 1;
    if (cmd.has_delete_in_phase() && (cmd.delete_in_phase() < 0 || cmd.delete_in_phase() > lastDeletionPhase)) {
        return Response::RespContextError;
    }

    Server_AbstractPlayer *startPlayer = game->getPlayer(cmd.start_player_id());
    Server_AbstractPlayer *targetPlayer = game->getPlayer(cmd.target_player_id());
    if (!startPlayer || !targetPlayer) {
        return Response::RespNameNotFound;
    }
    QString startZoneName = nameFromStdString(cmd.start_zone());
    Server_CardZone *startZone = startPlayer->getZones().value(startZoneName);
    bool playerTarget = !cmd.has_target_zone();
    Server_CardZone *targetZone = nullptr;
    if (!playerTarget) {
        targetZone = targetPlayer->getZones().value(nameFromStdString(cmd.target_zone()));
    }
    if (!startZone || (!targetZone && !playerTarget)) {
        return Response::RespNameNotFound;
    }
    if (startZone->getType() != ServerInfo_Zone::PublicZone) {
        return Response::RespContextError;
    }
    Server_Card *startCard = startZone->getCard(cmd.start_card_id());
    if (!startCard) {
        return Response::RespNameNotFound;
    }
    Server_Card *targetCard = nullptr;
    if (!playerTarget) {
        if (targetZone->getType() != ServerInfo_Zone::PublicZone) {
            return Response::RespContextError;
        }
        targetCard = targetZone->getCard(cmd.target_card_id());
    }

    Server_ArrowTarget *targetItem;
    if (playerTarget) {
        targetItem = targetPlayer;
    } else {
        targetItem = targetCard;
    }
    if (!targetItem) {
        return Response::RespNameNotFound;
    }

    for (Server_Arrow *temp : arrows) {
        if ((temp->getStartCard() == startCard) && (temp->getTargetItem() == targetItem)) {
            return Response::RespContextError;
        }
    }

    // Automated card effects: the spell's earlier targets, for "whenever you cast a spell that targets ..." (once per
    // spell).
    QList<Server_ArrowTarget *> priorSpellTargets;
    for (Server_Arrow *temp : arrows) {
        if (temp->getStartCard() == startCard) {
            priorSpellTargets.append(temp->getTargetItem());
        }
    }

    int currentPhase = game->turn().getActivePhase();
    int deletionPhase = cmd.has_delete_in_phase() ? cmd.delete_in_phase() : currentPhase;
    auto arrow = new Server_Arrow(game->generateArrowId(), startCard, targetItem, cmd.arrow_color(), currentPhase,
                                  deletionPhase);
    addArrow(arrow);
    // FIZZLE-SINGLE-TARGET: note whether the target is legal as the arrow is drawn, so resolution can tell a target
    // that became illegal (fizzle) from one that never was legal (refuse).
    if (game->getAutomateCardEffects() && startZone->getName() == ZoneNames::STACK) {
        quint64 legalLinks = 0;
        arrow->setDrawnLegality(arrowLegalityAtDraw(game, startPlayer, startCard, targetItem, &legalLinks));
        arrow->setDrawnLegalLinks(legalLinks);
    }
    // Automated card effects: an arrow from a spell or ability on a stack to a permanent is that permanent becoming
    // a target; offered once the command is done. Arrows from permanents are just pointers and note nothing.
    if (game->getAutomateCardEffects() && !playerTarget && startZone->getName() == ZoneNames::STACK &&
        targetZone->getName() == ZoneNames::TABLE && !targetCard->isOfferedTrigger()) {
        game->noteCardEvent(rules::TriggerSpec::Event::BecomesTarget, targetCard, startPlayer->getPlayerId(),
                            startCard);
    }

    if (game->getAutomateCardEffects() && playerTarget && startZone->getName() == ZoneNames::STACK &&
        !startCard->isOfferedTrigger()) {
        game->noteTargetedPlayer(targetPlayer->getPlayerId(), startPlayer->getPlayerId(), startCard);
    }

    // Only the caster choosing targets for their own spell counts; an arrow another player draws from it does not.
    if (game->getAutomateCardEffects() && startZone->getName() == ZoneNames::STACK && startPlayer == this) {
        game->noteSpellTargeted(startCard, targetItem, priorSpellTargets);
    }

    // CRIME (CR 700.13): the controller of a spell or ability on the stack targets an opponent, something an opponent
    // controls (permanent, spell or ability) or a card in an opponent's graveyard. One crime per spell or ability:
    // the mark sits on the card and holds for as long as it stays the same object (a zone change clears it), so a
    // removed and redrawn arrow does not commit a second one. An offered trigger or ability token is not counted on
    // either side (it is only an offer until resolved, and may be declined), which never gives a false crime. A
    // target a prompt or effect chooses without an arrow bypasses this.
    if (game->getAutomateCardEffects() && startZone->getName() == ZoneNames::STACK && startPlayer == this &&
        !startCard->isOfferedTrigger() && !startCard->getFaceDown() && targetPlayer != this &&
        !targetPlayer->getConceded()) {
        const QString targetZoneName = playerTarget ? QString() : targetZone->getName();
        const bool opposing =
            playerTarget || ((targetZoneName == ZoneNames::TABLE || targetZoneName == ZoneNames::GRAVE ||
                              targetZoneName == ZoneNames::STACK) &&
                             !targetCard->isOfferedTrigger());
        const QByteArray mark = "crimeCommittedAtZoneChange";
        if (opposing && startCard->property(mark.constData()).toInt() != startCard->getZoneChanges() + 1) {
            startCard->setProperty(mark.constData(), startCard->getZoneChanges() + 1);
            game->notePlayerEvent(rules::TriggerSpec::Event::CommitCrime, playerId);
        }
    }

    Event_CreateArrow event;
    ServerInfo_Arrow *arrowInfo = event.mutable_arrow_info();
    arrowInfo->set_id(arrow->getId());
    arrowInfo->set_start_player_id(startPlayer->getPlayerId());
    arrowInfo->set_start_zone(startZoneName.toStdString());
    arrowInfo->set_start_card_id(startCard->getId());
    arrowInfo->set_target_player_id(targetPlayer->getPlayerId());
    if (!playerTarget) {
        arrowInfo->set_target_zone(cmd.target_zone());
        arrowInfo->set_target_card_id(cmd.target_card_id());
    }
    arrowInfo->mutable_arrow_color()->CopyFrom(cmd.arrow_color());
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdDeleteArrow(const Command_DeleteArrow &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    if (!deleteArrow(cmd.arrow_id())) {
        return Response::RespNameNotFound;
    }

    Event_DeleteArrow event;
    event.set_arrow_id(cmd.arrow_id());
    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdSetCardAttr(const Command_SetCardAttr &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    const QString zoneName = nameFromStdString(cmd.zone());
    const QString value = nameFromStdString(cmd.attr_value());
    // Automated card effects: tapping an untapped permanent, or untapping tapped permanent(s) (single or untap-all),
    // may set off "whenever ... becomes tapped/untapped" triggers.
    // A single permanent tapped or untapped by hand goes through the tap mutator, which raises the trigger only
    // when the game automates card effects.
    if (cmd.attribute() == AttrTapped && cmd.card_id() != -1 && zoneName == ZoneNames::TABLE &&
        (value == QLatin1String("1") || value == QLatin1String("0"))) {
        Server_CardZone *table = zones.value(zoneName);
        if (Server_Card *card = table ? table->getCard(cmd.card_id()) : nullptr) {
            mutators::setCardTapped(this, ges, card, value == QLatin1String("1"), true);
            return Response::RespOk;
        }
    }
    // Untapping everything at once (card id -1) may set off "becomes untapped" triggers for each card that changed.
    QList<Server_Card *> untapCandidates;
    if (game->getAutomateCardEffects() && cmd.attribute() == AttrTapped && zoneName == ZoneNames::TABLE &&
        cmd.card_id() == -1 && value == QLatin1String("0")) {
        if (Server_CardZone *table = zones.value(zoneName)) {
            for (Server_Card *card : table->getCards()) {
                if (card->getTapped() && !card->getFaceDown() && !card->isOfferedTrigger()) {
                    untapCandidates.append(card);
                }
            }
        }
    }
    // TRIGGER-MODES-5: the face a permanent showed before the player turned it over by hand.
    QString faceBefore;
    if (cmd.attribute() == AttrActiveFace && zoneName == ZoneNames::TABLE) {
        if (Server_CardZone *table = zones.value(zoneName)) {
            if (const Server_Card *shown = table->getCard(cmd.card_id())) {
                faceBefore = shown->getActiveFace();
            }
        }
    }
    // #1212: the P/T each card showed before the edit, so the edit is kept as a change on top of it.
    QHash<int, QString> ptBefore;
    if (cmd.attribute() == AttrPT) {
        if (Server_CardZone *zone = zones.value(zoneName)) {
            for (const Server_Card *card : zone->getCards()) {
                if (cmd.card_id() == -1 || card->getId() == cmd.card_id()) {
                    ptBefore.insert(card->getId(), card->getPT());
                }
            }
        }
    }
    const Response::ResponseCode response =
        setCardAttrHelper(ges, playerId, zoneName, cmd.card_id(), cmd.attribute(), value);
    if (response == Response::RespOk) {
        for (Server_Card *card : untapCandidates) {
            if (!card->getTapped()) {
                game->noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
            }
        }
    }
    if (response == Response::RespOk && cmd.attribute() == AttrPT) {
        markPtOverride(zoneName, cmd.card_id(), value, ptBefore);
    }
    // TRIGGER-MODES-4: switching a Room on the battlefield to a half that was still locked unlocks that door.
    if (response == Response::RespOk && cmd.attribute() == AttrActiveFace && zoneName == ZoneNames::TABLE) {
        if (Server_CardZone *table = zones.value(zoneName)) {
            unlockDoorAndNoteFully(game, table->getCard(cmd.card_id()));
            game->noteTransformed(table->getCard(cmd.card_id()), faceBefore, Server_Game::TransformBy::Hand);
        }
    }
    return response;
}

void Server_AbstractPlayer::markPtOverride(const QString &zoneName,
                                           int cardId,
                                           const QString &value,
                                           const QHash<int, QString> &ptBefore)
{
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    Server_CardZone *zone = zones.value(zoneName);
    if (!game->getAutomateCardEffects() || !library || !zone || zoneName != ZoneNames::TABLE) {
        return;
    }
    // An empty value, or the card's own base, hands P/T back to the server. A plain number otherwise is kept as a
    // change on top of the automated P/T (#1212: statics such as anthems still apply); anything else (`*/*`) is the
    // player's number and stays until they clear it.
    int valuePower = 0;
    int valueToughness = 0;
    const bool isNumber = rules::parsePT(value, valuePower, valueToughness);
    for (Server_Card *card : zone->getCards()) {
        if ((cardId != -1 && card->getId() != cardId) || card->getFaceDown()) {
            continue; // a face-down card's P/T is not the player's to override
        }
        int basePower = 0;
        int baseToughness = 0;
        const bool clears =
            value.isEmpty() || (isNumber && serverrules::basePtOf(*library, card, basePower, baseToughness) &&
                                basePower == valuePower && baseToughness == valueToughness);
        if (clears) {
            card->setPtOverride(false);
            card->setManualPtDelta(0, 0);
            continue;
        }
        int beforePower = 0;
        int beforeToughness = 0;
        if (isNumber && rules::parsePT(ptBefore.value(card->getId()), beforePower, beforeToughness)) {
            card->setPtOverride(false);
            card->setManualPtDelta(card->getManualPowerDelta() + valuePower - beforePower,
                                   card->getManualToughnessDelta() + valueToughness - beforeToughness);
        } else {
            card->setPtOverride(true);
            card->setManualPtDelta(0, 0); // the player's number replaces any earlier adjustment
        }
    }
}

Response::ResponseCode Server_AbstractPlayer::cmdSetCardCounter(const Command_SetCardCounter &cmd,
                                                                ResponseContainer & /*rc*/,
                                                                GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone()));
    if (!zone) {
        return Response::RespNameNotFound;
    }
    if (!zone->hasCoords()) {
        return Response::RespContextError;
    }

    Server_Card *card = zone->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }

    // A named counter picks its own id; an unnamed one behaves exactly as before.
    if (cmd.has_counter_type() && !cmd.counter_type().empty()) {
        const QString type = QString::fromStdString(cmd.counter_type());
        if (card->counterIdForType(type) < 0) {
            return Response::RespInvalidData;
        }
        mutators::setCardCounterByType(ges, playerId, zone, card, type, cmd.counter_value());
        return Response::RespOk;
    }
    mutators::setCardCounter(ges, playerId, zone, card, cmd.counter_id(), QString(), cmd.counter_value());

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::cmdIncCardCounter(const Command_IncCardCounter &cmd,
                                                                ResponseContainer & /*rc*/,
                                                                GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone()));
    if (!zone) {
        return Response::RespNameNotFound;
    }
    if (!zone->hasCoords()) {
        return Response::RespContextError;
    }

    Server_Card *card = zone->getCard(cmd.card_id());
    if (!card) {
        return Response::RespNameNotFound;
    }

    Event_SetCardCounter event;
    event.set_zone_name(zone->getName().toStdString());
    event.set_card_id(card->getId());
    if (!card->incrementCounter(cmd.counter_id(), cmd.counter_delta(), &event)) {
        return Response::RespOk;
    }

    ges.enqueueGameEvent(event, playerId);

    return Response::RespOk;
}

Response::ResponseCode
Server_AbstractPlayer::cmdDumpZone(const Command_DumpZone &cmd, ResponseContainer &rc, GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }

    Server_AbstractPlayer *otherPlayer = game->getPlayer(cmd.player_id());
    if (!otherPlayer) {
        return Response::RespNameNotFound;
    }
    Server_CardZone *zone = otherPlayer->getZones().value(nameFromStdString(cmd.zone_name()));
    if (!zone) {
        return Response::RespNameNotFound;
    }
    if (!((zone->getType() == ServerInfo_Zone::PublicZone) || (this == otherPlayer))) {
        return Response::RespContextError;
    }

    int numberCards = cmd.number_cards();
    if (numberCards < -1) {
        return Response::RespContextError; // -1 is the whole zone; the number is logged to everyone as it is
    }
    const QList<Server_Card *> &cards = zone->getCards();
    const auto cardRange = dumpZoneCardRange(cards.size(), numberCards, cmd.is_reversed());

    auto *re = new Response_DumpZone;
    ServerInfo_Zone *zoneInfo = re->mutable_zone_info();
    zoneInfo->set_name(zone->getName().toStdString());
    zoneInfo->set_type(zone->getType());
    zoneInfo->set_with_coords(zone->hasCoords());
    zoneInfo->set_card_count(cards.size());

    for (qsizetype findId = cardRange.first; findId < cardRange.second; ++findId) {
        Server_Card *card = cards.at(findId);
        QString displayedName = effecthandlers::sourceLabelOf(card);
        ServerInfo_Card *cardInfo = zoneInfo->add_card_list();
        if (!card->getFaceDown()) {
            cardInfo->set_provider_id(card->getProviderId().toStdString());
        }
        cardInfo->set_name(displayedName.toStdString());
        if (!card->getFaceDown() && !card->getFoil().isEmpty()) {
            cardInfo->set_foil(card->getFoil().toStdString());
        }
        if (zone->getType() == ServerInfo_Zone::HiddenZone) {
            cardInfo->set_id(static_cast<int>(findId));
        } else {
            cardInfo->set_id(card->getId());
            cardInfo->set_x(card->getX());
            cardInfo->set_y(card->getY());
            cardInfo->set_face_down(card->getFaceDown());
            cardInfo->set_tapped(card->getTapped());
            cardInfo->set_attacking(card->getAttacking());
            cardInfo->set_color(card->getColor().toStdString());
            cardInfo->set_pt(card->getPT().toStdString());
            cardInfo->set_annotation(card->getAnnotation().toStdString());
            cardInfo->set_destroy_on_zone_change(card->getDestroyOnZoneChange());
            cardInfo->set_doesnt_untap(card->getDoesntUntap());
            if (card->getDamage() > 0) {
                cardInfo->set_damage(card->getDamage());
            }

            QMapIterator<int, int> cardCounterIterator(card->getCounters());
            while (cardCounterIterator.hasNext()) {
                cardCounterIterator.next();
                ServerInfo_CardCounter *counterInfo = cardInfo->add_counter_list();
                counterInfo->set_id(cardCounterIterator.key());
                counterInfo->set_value(cardCounterIterator.value());
                if (const QString type = card->getCounterType(cardCounterIterator.key()); !type.isEmpty()) {
                    counterInfo->set_counter_type(type.toStdString());
                }
            }

            if (card->getParentCard()) {
                cardInfo->set_attach_player_id(card->getParentCard()->getZone()->getPlayer()->getPlayerId());
                cardInfo->set_attach_zone(card->getParentCard()->getZone()->getName().toStdString());
                cardInfo->set_attach_card_id(card->getParentCard()->getId());
            }
        }
    }
    if (zone->getType() == ServerInfo_Zone::HiddenZone) {
        // -1 asks for the whole zone, so every card in it counts as looked at.
        zone->setCardsBeingLookedAt(numberCards == -1 ? int(cards.size()) : numberCards);

        Event_DumpZone event;
        event.set_zone_owner_id(otherPlayer->getPlayerId());
        event.set_zone_name(zone->getName().toStdString());
        event.set_number_cards(numberCards);
        event.set_is_reversed(cmd.is_reversed());
        ges.enqueueGameEvent(event, playerId);
    }
    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::resolveRevealZone(const std::string &zoneName,
                                                                bool hasRecipient,
                                                                int recipientId,
                                                                Server_CardZone *&zone)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }

    if (hasRecipient && !game->getPlayer(recipientId)) {
        return Response::RespNameNotFound;
    }

    zone = zones.value(nameFromStdString(zoneName));
    if (!zone) {
        return Response::RespNameNotFound;
    }

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::cmdRevealRandomCards(const Command_RevealRandomCards &cmd,
                                                                   ResponseContainer & /*rc*/,
                                                                   GameEventStorage &ges)
{
    if (cmd.number_of_cards() <= 0) {
        return Response::RespInvalidData;
    }

    Server_CardZone *zone = nullptr;
    const Response::ResponseCode result =
        resolveRevealZone(cmd.zone_name(), cmd.has_player_id(), cmd.player_id(), zone);
    if (result != Response::RespOk) {
        return result;
    }

    auto candidates = zone->getCards();
    if (cmd.number_of_cards() > candidates.size()) {
        return Response::RespContextError;
    }

    // Partial Fisher-Yates on a copy: each physical card can appear only once,
    // and the hand's order and contents stay unchanged.
    randompick::partialShuffle(candidates, cmd.number_of_cards());
    const QList<Server_Card *> cardsToReveal = candidates.mid(0, cmd.number_of_cards());

    // -2 in the public event tells other participants only how many cards were revealed.
    return revealCards(zone, cardsToReveal, {-2}, cmd.has_player_id(), cmd.player_id(), false, ges);
}

Response::ResponseCode
Server_AbstractPlayer::cmdRevealCards(const Command_RevealCards &cmd, ResponseContainer & /*rc*/, GameEventStorage &ges)
{
    Server_CardZone *zone = nullptr;
    const Response::ResponseCode result =
        resolveRevealZone(cmd.zone_name(), cmd.has_player_id(), cmd.player_id(), zone);
    if (result != Response::RespOk) {
        return result;
    }

    if (cmd.top_cards() < -1) {
        return Response::RespContextError;
    }

    QList<Server_Card *> cardsToReveal;
    if (cmd.top_cards() != -1) {
        for (int i = 0; i < cmd.top_cards(); i++) {
            Server_Card *card = zone->getCard(i);
            if (!card) {
                return Response::RespNameNotFound;
            }
            cardsToReveal.append(card);
        }
    } else if (cmd.card_id_size() == 0) {
        cardsToReveal = zone->getCards();
    } else if (cmd.card_id_size() == 1 && cmd.card_id(0) == -2) {
        // If there is a single card_id with value -2 (ie
        // Player::RANDOM_CARD_FROM_ZONE), pick a random card.
        //
        // This is to be compatible with clients supporting a single card_id
        // value, which send value -2 to request a random card.
        if (zone->getCards().isEmpty()) {
            return Response::RespContextError;
        }

        cardsToReveal.append(zone->getCards().at(randompick::index(zone->getCards().size())));
    } else {
        for (auto cardId : cmd.card_id()) {
            Server_Card *card = zone->getCard(cardId);
            if (!card) {
                return Response::RespNameNotFound;
            }
            cardsToReveal.append(card);
        }
    }

    const QList<int> cardIdsForOthers(cmd.card_id().begin(), cmd.card_id().end());
    return revealCards(zone, cardsToReveal, cardIdsForOthers, cmd.has_player_id(), cmd.player_id(),
                       cmd.grant_write_access(), ges);
}

Response::ResponseCode Server_AbstractPlayer::revealCards(Server_CardZone *zone,
                                                          const QList<Server_Card *> &cardsToReveal,
                                                          const QList<int> &cardIdsForOthers,
                                                          bool hasRecipient,
                                                          int recipientId,
                                                          bool grantWriteAccess,
                                                          GameEventStorage &ges)
{
    Event_RevealCards eventOthers;
    eventOthers.set_grant_write_access(grantWriteAccess);
    eventOthers.set_zone_name(zone->getName().toStdString());
    eventOthers.set_number_of_cards(cardsToReveal.size());
    for (int cardId : cardIdsForOthers) {
        eventOthers.add_card_id(cardId);
    }
    if (hasRecipient) {
        eventOthers.set_other_player_id(recipientId);
    }

    Event_RevealCards eventPrivate(eventOthers);

    for (auto card : cardsToReveal) {
        ServerInfo_Card *cardInfo = eventPrivate.add_cards();

        cardInfo->set_id(card->getId());
        cardInfo->set_provider_id(card->getProviderId().toStdString());
        cardInfo->set_name(card->getName().toStdString());
        if (!card->getFoil().isEmpty()) {
            cardInfo->set_foil(card->getFoil().toStdString());
        }
        cardInfo->set_x(card->getX());
        cardInfo->set_y(card->getY());
        cardInfo->set_face_down(card->getFaceDown());
        cardInfo->set_tapped(card->getTapped());
        cardInfo->set_attacking(card->getAttacking());
        cardInfo->set_color(card->getColor().toStdString());
        cardInfo->set_pt(card->getPT().toStdString());
        cardInfo->set_annotation(card->getAnnotation().toStdString());
        cardInfo->set_destroy_on_zone_change(card->getDestroyOnZoneChange());
        cardInfo->set_doesnt_untap(card->getDoesntUntap());
        if (card->getDamage() > 0) {
            cardInfo->set_damage(card->getDamage());
        }

        QMapIterator<int, int> cardCounterIterator(card->getCounters());
        while (cardCounterIterator.hasNext()) {
            cardCounterIterator.next();
            ServerInfo_CardCounter *counterInfo = cardInfo->add_counter_list();
            counterInfo->set_id(cardCounterIterator.key());
            counterInfo->set_value(cardCounterIterator.value());
            if (const QString type = card->getCounterType(cardCounterIterator.key()); !type.isEmpty()) {
                counterInfo->set_counter_type(type.toStdString());
            }
        }

        if (card->getParentCard()) {
            cardInfo->set_attach_player_id(card->getParentCard()->getZone()->getPlayer()->getPlayerId());
            cardInfo->set_attach_zone(card->getParentCard()->getZone()->getName().toStdString());
            cardInfo->set_attach_card_id(card->getParentCard()->getId());
        }
    }

    if (hasRecipient) {
        if (grantWriteAccess) {
            zone->addWritePermission(recipientId);
        }

        if (isJudge()) {
            ges.setOverwriteOwnership(true);
        }

        ges.enqueueGameEvent(eventPrivate, playerId, GameEventStorageItem::SendToPrivate, recipientId);
        ges.enqueueGameEvent(eventOthers, playerId, GameEventStorageItem::SendToOthers);
    } else {
        if (grantWriteAccess) {
            const QList<int> playerIds = game->getPlayers().keys();
            for (int anyPlayerId : playerIds) {
                zone->addWritePermission(anyPlayerId);
            }
        }

        ges.enqueueGameEvent(eventPrivate, playerId);
    }

    return Response::RespOk;
}

Response::ResponseCode Server_AbstractPlayer::cmdChangeZoneProperties(const Command_ChangeZoneProperties &cmd,
                                                                      ResponseContainer & /* rc */,
                                                                      GameEventStorage &ges)
{
    if (!game->getGameStarted()) {
        return Response::RespGameNotStarted;
    }
    if (conceded) {
        return Response::RespContextError;
    }
    Server_CardZone *zone = zones.value(nameFromStdString(cmd.zone_name()));
    if (!zone) {
        return Response::RespNameNotFound;
    }

    Event_ChangeZoneProperties event;
    event.set_zone_name(cmd.zone_name());

    // Neither value set -> error.
    if (!cmd.has_always_look_at_top_card() && !cmd.has_always_reveal_top_card()) {
        return Response::RespContextError;
    }

    // Neither value changed -> error.
    bool alwaysRevealChanged =
        cmd.has_always_reveal_top_card() && zone->getOwnAlwaysRevealTopCard() != cmd.always_reveal_top_card();
    bool alwaysLookAtTopChanged =
        cmd.has_always_look_at_top_card() && zone->getOwnAlwaysLookAtTopCard() != cmd.always_look_at_top_card();
    if (!alwaysRevealChanged && !alwaysLookAtTopChanged) {
        return Response::RespContextError;
    }

    if (cmd.has_always_reveal_top_card()) {
        zone->setAlwaysRevealTopCard(cmd.always_reveal_top_card());
        event.set_always_reveal_top_card(cmd.always_reveal_top_card());
    }
    if (cmd.has_always_look_at_top_card()) {
        zone->setAlwaysLookAtTopCard(cmd.always_look_at_top_card());
        event.set_always_look_at_top_card(cmd.always_look_at_top_card());
    }
    ges.enqueueGameEvent(event, playerId);
    return Response::RespOk;
}

void Server_AbstractPlayer::getInfo(ServerInfo_Player *info,
                                    Server_AbstractParticipant *recipient,
                                    bool omniscient,
                                    bool withUserInfo)
{
    Server_AbstractParticipant::getInfo(info, recipient, omniscient, withUserInfo);

    // Deck lists are only shared with other players when the game is in Open Decklists mode,
    // so a player joining an open lobby can see every deck that was loaded before they joined.
    if (deck &&
        (recipient == this || game->getShareDecklistsOnLoad() || game->controlsTestPlayer(recipient, playerId))) {
        info->set_deck_list(deck->writeToString_Native().toStdString());
    }

    for (Server_Arrow *arrow : arrows) {
        arrow->getInfo(info->add_arrow_list());
    }

    for (Server_CardZone *zone : zones) {
        zone->getInfo(info->add_zone_list(), recipient, omniscient);
    }
}

void Server_AbstractPlayer::getPlayerProperties(ServerInfo_PlayerProperties &result)
{
    result.set_conceded(conceded);
    result.set_sideboard_locked(sideboardLocked);
    result.set_freeform_battlefield(freeformBattlefield);
    result.set_ready_start(readyStart);
    result.set_kept_opening_hand(game->getGameStarted() && game->hasKeptOpeningHand(playerId));
    if (deck) {
        result.set_deck_hash(deck->getDeckHash().toStdString());
        const auto &playmat = deck->getPlaymat();
        auto *playmatParams = result.mutable_playmat_params();
        playmatParams->set_card_name(playmat.card.name.toStdString());
        playmatParams->set_card_provider_id(playmat.card.providerId.toStdString());
        playmatParams->set_margin_pct_l(playmat.params.marginPctL);
        playmatParams->set_margin_pct_r(playmat.params.marginPctR);
        playmatParams->set_vertical_offset(playmat.params.verticalOffset);
        playmatParams->set_zoom(playmat.params.zoom);
    }
}
