#include "server_commander_party.h"

#include "server.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_rules_support.h"

#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_commander_party.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/clamped_arithmetic.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The SVars a party card's script may define. One EffectStatic entry carries
// whichever ones the script has; the effect machinery reads them like any
// resolved Effect's.
const QString kPartyStatic = QStringLiteral("CP_Static");
const QString kPartyTrigger = QStringLiteral("CP_Trigger");
const QString kPartyReplacement = QStringLiteral("CP_Replacement");

Server_Card *findCardInZone(Server_CardZone *zone, int id)
{
    for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
        if (card && card->getId() == id) {
            return card;
        }
    }
    return nullptr;
}

Server_CardZone *commandZoneOf(Server_Player *player)
{
    return player ? player->getZones().value(ZoneNames::COMMAND) : nullptr;
}

} // namespace

void Server_CommanderParty::init(Server_Game *_game, const rules::party::PartyRulesetDef *_ruleset)
{
    game = _game;
    // A second game in the same session starts from a clean table: drop the old effects by id.
    clearEffects();
    ruleset = _ruleset;
    position = ruleset ? ruleset->startIndex : 0;
    counters.clear();
    cards.clear();
    statuses.clear();
    playerCounters.clear();
    playerPositions.clear();
    cardTokens.clear();
    cardEffects.clear();
    if (!ruleset) {
        return;
    }
    for (const rules::party::PartyCounterDef &def : ruleset->counters) {
        if (!def.perPlayer) {
            counters.insert(def.key, def.initial);
        }
    }
}

int Server_CommanderParty::getPlayerPosition(int playerId) const
{
    return playerPositions.value(playerId, ruleset ? ruleset->startIndex : 0);
}

int Server_CommanderParty::getCounter(const QString &key) const
{
    return counters.value(key, 0);
}

int Server_CommanderParty::getPlayerCounter(int playerId, const QString &key) const
{
    return playerCounters.value(playerId).value(key, 0);
}

QString Server_CommanderParty::getPlayerCard(int playerId) const
{
    return cards.value(playerId);
}

QString Server_CommanderParty::getPlayerStatus(int playerId) const
{
    return statuses.value(playerId);
}

const rules::party::PartyCardDef *Server_CommanderParty::findCard(const QString &cardId) const
{
    if (!ruleset) {
        return nullptr;
    }
    for (const rules::party::PartyCardDef &card : ruleset->cards) {
        if (card.id == cardId) {
            return &card;
        }
    }
    return nullptr;
}

const rules::party::PartySpaceDef *Server_CommanderParty::findSpace(const QString &spaceId) const
{
    if (!ruleset) {
        return nullptr;
    }
    for (const rules::party::PartySpaceDef &space : ruleset->spaces) {
        if (space.id == spaceId) {
            return &space;
        }
    }
    return nullptr;
}

const rules::party::PartyCounterDef *Server_CommanderParty::findCounterDef(const QString &key, bool perPlayer) const
{
    if (!ruleset) {
        return nullptr;
    }
    for (const rules::party::PartyCounterDef &def : ruleset->counters) {
        if (def.key == key && def.perPlayer == perPlayer) {
            return &def;
        }
    }
    return nullptr;
}

const rules::party::PartyStatusDef *Server_CommanderParty::findStatus(const QString &statusId) const
{
    if (!ruleset) {
        return nullptr;
    }
    for (const rules::party::PartyStatusDef &status : ruleset->statuses) {
        if (status.id == statusId) {
            return &status;
        }
    }
    return nullptr;
}

void Server_CommanderParty::fillState(Event_GameStateChanged &event) const
{
    if (!active()) {
        return;
    }
    ServerInfo_CommanderParty *state = event.mutable_commander_party();
    state->set_ruleset_id(ruleset->id.toStdString());
    state->set_name(ruleset->name.toStdString());
    state->set_summary(ruleset->summary.toStdString());
    state->set_board_name(ruleset->boardName.toStdString());
    state->set_position_label(ruleset->positionLabel.toStdString());
    state->set_setup(ruleset->setup.toStdString());
    state->set_position_per_player(ruleset->positionPerPlayer);
    state->set_ring(ruleset->ring);
    state->set_position_enabled(ruleset->positionEnabled);
    state->set_position(position);
    for (const rules::party::PartyCardDef &card : ruleset->cards) {
        ServerInfo_PartyCard *out = state->add_cards();
        out->set_card_id(card.id.toStdString());
        out->set_name(card.name.toStdString());
        out->set_subtitle(card.subtitle.toStdString());
        out->set_text(card.text.toStdString());
        out->set_documented(card.documented);
    }
    for (const rules::party::PartySpaceDef &space : ruleset->spaces) {
        ServerInfo_PartySpace *out = state->add_spaces();
        out->set_space_id(space.id.toStdString());
        out->set_name(space.name.toStdString());
        out->set_text(space.text.toStdString());
        out->set_documented(space.documented);
    }
    for (const rules::party::PartyCounterDef &def : ruleset->counters) {
        ServerInfo_PartyCounterDef *out = state->add_counter_defs();
        out->set_key(def.key.toStdString());
        out->set_label(def.label.toStdString());
        out->set_initial(def.initial);
        out->set_min(def.min);
        out->set_max(def.max);
        out->set_per_player(def.perPlayer);
        out->set_moves_to(def.movesTo.toStdString());
    }
    for (const rules::party::PartyStatusDef &status : ruleset->statuses) {
        ServerInfo_PartyStatusDef *out = state->add_status_defs();
        out->set_status_id(status.id.toStdString());
        out->set_label(status.label.toStdString());
        out->set_text(status.text.toStdString());
    }
    for (auto it = counters.constBegin(); it != counters.constEnd(); ++it) {
        ServerInfo_PartyCounter *out = state->add_counters();
        out->set_key(it.key().toStdString());
        out->set_value(it.value());
    }
    if (!game) {
        return;
    }
    for (int playerId : game->getSeatOrder()) {
        Server_Player *player = qobject_cast<Server_Player *>(game->getParticipants().value(playerId));
        if (!player) {
            continue;
        }
        ServerInfo_PartyPlayer *out = state->add_players();
        out->set_player_id(playerId);
        out->set_card_id(cards.value(playerId).toStdString());
        out->set_status_id(statuses.value(playerId).toStdString());
        out->set_position(ruleset->positionPerPlayer ? getPlayerPosition(playerId) : -1);
        const QHash<QString, int> &own = playerCounters.value(playerId);
        for (auto it = own.constBegin(); it != own.constEnd(); ++it) {
            ServerInfo_PartyCounter *counter = out->add_counters();
            counter->set_key(it.key().toStdString());
            counter->set_value(it.value());
        }
    }
}

bool Server_CommanderParty::chooseCard(Server_Player *player, const QString &cardId, GameEventStorage &ges)
{
    if (!active() || !player || player->getConceded() || cards.contains(player->getPlayerId())) {
        return false;
    }
    const rules::party::PartyCardDef *def = findCard(cardId);
    Server_CardZone *command = commandZoneOf(player);
    if (!def || !command) {
        return false;
    }

    Server_Card *token = player->createTokenCard(command, {def->name, QString(), def->scriptKey},
                                                 int(command->getCards().size()), 0, def->text, true, ges, false);
    if (!token) {
        return false;
    }
    cards.insert(player->getPlayerId(), cardId);
    cardTokens.insert(player->getPlayerId(), token->getId());
    refreshEffects(ges);
    return true;
}

bool Server_CommanderParty::setPosition(int value, int playerId, GameEventStorage & /*ges*/)
{
    if (!active() || !ruleset->positionEnabled || ruleset->spaces.isEmpty() || value < 0 ||
        value >= ruleset->spaces.size()) {
        return false;
    }
    if (ruleset->positionPerPlayer) {
        if (!game || playerId < 0 || !game->getPlayers().contains(playerId)) {
            return false;
        }
        if (playerPositions.value(playerId, ruleset->startIndex) == value) {
            return false;
        }
        playerPositions.insert(playerId, value);
        return true;
    }
    if (position == value) {
        return false;
    }
    position = value;
    return true;
}

bool Server_CommanderParty::advancePosition(int delta, int playerId, GameEventStorage &ges)
{
    if (!active() || !ruleset->positionEnabled || ruleset->spaces.isEmpty()) {
        return false;
    }
    const int count = int(ruleset->spaces.size());
    const int from = ruleset->positionPerPlayer ? getPlayerPosition(playerId) : position;
    int next;
    if (ruleset->ring) {
        // A client picks the amount, so do the modulo in 64 bits: from + delta must not overflow int.
        const qint64 next64 = qint64(from) + delta;
        next = int(((next64 % count) + count) % count);
    } else {
        next = addClamped(from, delta, 0, count - 1);
    }
    return setPosition(next, playerId, ges);
}

bool Server_CommanderParty::changeCounter(const QString &key, int delta, GameEventStorage & /*ges*/)
{
    const rules::party::PartyCounterDef *def = findCounterDef(key, false);
    if (!active() || !def) {
        return false;
    }
    const int before = counters.value(key, def->initial);
    // The delta comes from the client: addClamped cannot wrap on a huge one.
    const int value = addClamped(before, delta, def->min, def->max);
    if (value == before) {
        return false;
    }
    counters.insert(key, value);
    return true;
}

bool Server_CommanderParty::changePlayerCounter(int playerId, const QString &key, int delta, GameEventStorage & /*ges*/)
{
    const rules::party::PartyCounterDef *def = findCounterDef(key, true);
    if (!active() || !def || !game || !game->getPlayers().contains(playerId)) {
        return false;
    }
    const int before = playerCounters.value(playerId).value(key, def->initial);
    const int value = addClamped(before, delta, def->min, def->max);
    if (value == before) {
        return false;
    }
    playerCounters[playerId].insert(key, value);
    return true;
}

bool Server_CommanderParty::setStatus(int playerId, const QString &statusId, GameEventStorage & /*ges*/)
{
    if (!active() || !game || !game->getPlayers().contains(playerId)) {
        return false;
    }
    if (statusId.isEmpty()) {
        statuses.remove(playerId);
        return true;
    }
    if (!findStatus(statusId)) {
        return false;
    }
    statuses.insert(playerId, statusId);
    return true;
}

bool Server_CommanderParty::moveCounters(const QString &fromKey,
                                         const QString &toKey,
                                         int playerId,
                                         int amount,
                                         GameEventStorage &ges)
{
    if (!active() || !game || !game->getPlayers().contains(playerId)) {
        return false;
    }
    const rules::party::PartyCounterDef *toDef = findCounterDef(toKey, true);
    const rules::party::PartyCounterDef *fromDef = findCounterDef(fromKey, false);
    if (!toDef || !fromDef) {
        return false;
    }
    // A counter still at its catalog initial value is not stored until it first changes.
    const int available = counters.value(fromKey, fromDef->initial);
    if (available <= 0) {
        return false;
    }
    const int current = playerCounters.value(playerId).value(toKey, toDef->initial);
    // Move what both sides can hold: never lose counters to the target's maximum.
    const int moved = qMin(amount < 0 ? available : qMin(amount, available), qMax(0, toDef->max - current));
    if (moved <= 0) {
        return false;
    }
    changeCounter(fromKey, -moved, ges);
    changePlayerCounter(playerId, toKey, moved, ges);
    return true;
}

void Server_CommanderParty::clearEffects()
{
    if (!game) {
        return;
    }
    for (auto it = cardEffects.constBegin(); it != cardEffects.constEnd(); ++it) {
        game->removeEffectStaticById(it.value());
    }
    cardEffects.clear();
    if (spaceEffect >= 0) {
        game->removeEffectStaticById(spaceEffect);
        spaceEffect = -1;
    }
}

void Server_CommanderParty::refreshEffects(GameEventStorage & /*ges*/)
{
    clearEffects();
    if (!active() || !game || !game->getAutomateCardEffects() || !game->getRoom()) {
        return;
    }
    const rules::CardScriptLibrary *library = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    for (auto it = cardTokens.constBegin(); it != cardTokens.constEnd(); ++it) {
        Server_Player *player = qobject_cast<Server_Player *>(game->getParticipants().value(it.key()));
        const rules::party::PartyCardDef *def = findCard(cards.value(it.key()));
        Server_Card *token = findCardInZone(commandZoneOf(player), it.value());
        if (!player || !def || !token || def->scriptKey.isEmpty()) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(*library, token);
        if (!face) {
            continue;
        }
        EffectStatic entry;
        entry.controllerId = it.key();
        entry.sourcePlayerId = it.key();
        entry.sourceCardId = token->getId();
        entry.sourceCard = token;
        entry.sourceSerial = token->getSerial();
        for (const QString &name : {kPartyStatic, kPartyTrigger, kPartyReplacement}) {
            if (!face->svars.contains(name)) {
                continue;
            }
            if (name == kPartyStatic) {
                entry.statics.append(name);
            } else if (name == kPartyTrigger) {
                entry.triggers.append(name);
            } else {
                entry.replacements.append(name);
            }
        }
        if (entry.statics.isEmpty() && entry.triggers.isEmpty() && entry.replacements.isEmpty()) {
            continue;
        }
        entry.duration = serverrules::Duration::permanent();
        cardEffects.insert(it.key(), game->addEffectStatic(entry));
    }
}
