/***************************************************************************
 *   Copyright (C) 2008 by Max-Wilhelm Bruker   *
 *   brukie@laptop   *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.             *
 ***************************************************************************/
#include "server_game.h"

#include "../server.h"
#include "../server_database_interface.h"
#include "../server_protocolhandler.h"
#include "../server_room.h"
#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/effects/gain_control_duration.h"
#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_arrowtarget.h"
#include "game/server_deck_validation_strategy.h"
#include "game/server_effect_statics.h"
#include "game/server_game_lifecycle_strategy.h"
#include "game/server_keyword_statics.h"
#include "game/server_match_result_strategy.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_capabilities.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "libcockatrice/protocol/pb/card_attributes.pb.h"
#include "libcockatrice/protocol/pb/command_move_card.pb.h"
#include "libcockatrice/protocol/pb/game_event.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_gametype.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_replay_match.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_user.pb.h"
#include "libcockatrice/protocol/pb/session_event.pb.h"
#include "server_abstract_player.h"
#include "server_abstractuserinterface.h"
#include "server_arrow.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_etb_counters.h"
#include "server_gap_recorder.h"
#include "server_life_statics.h"
#include "server_mutators.h"
#include "server_phasing.h"
#include "server_player.h"
#include "server_prerelease_deck_validation.h"
#include "server_prerelease_event.h"
#include "server_response_containers.h"
#include "server_saga.h"
#include "server_spectator.h"

#include <QDebug>
#include <QElapsedTimer>
#include <QMutexLocker>
#include <QReadWriteLock>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QSharedPointer>
#include <QStringList>
#include <QTimer>
#include <algorithm>
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/context_deck_select.pb.h>
#include <libcockatrice/protocol/pb/context_ping_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_closed.pb.h>
#include <libcockatrice/protocol/pb/event_game_host_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_join.pb.h>
#include <libcockatrice/protocol/pb/event_kicked.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_player_order_changed.pb.h>
#include <libcockatrice/protocol/pb/event_player_properties_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prerelease.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_replay_added.pb.h>
#include <libcockatrice/protocol/pb/event_roll_die.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_set_active_player.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/event_stack_changed.pb.h>
#include <libcockatrice/protocol/pb/game_replay.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/hand_size_static.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/untap_other_static.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <qlogging.h>
#include <qnamespace.h>
#include <string>

Server_Game::Server_Game(const GameConfig &config, Server_Room *_room)
    : QObject(), room(_room), nextPlayerId(0), hostId(0), creatorInfo(new ServerInfo_User(config.creatorInfo)),
      gameStarted(false), gameClosed(false), gameId(config.gameId), description(config.description.simplified()),
      password(config.password), maxPlayers(config.maxPlayers), gameTypes(config.gameTypes), activePlayer(-1),
      activePhase(-1), onlyBuddies(config.onlyBuddies), onlyRegistered(config.onlyRegistered),
      spectatorsAllowed(config.spectatorsAllowed), spectatorsNeedPassword(config.spectatorsNeedPassword),
      spectatorsCanTalk(config.spectatorsCanTalk), spectatorsSeeEverything(config.spectatorsSeeEverything),
      startingLifeTotal(config.startingLifeTotal), shareDecklistsOnLoad(config.shareDecklistsOnLoad),
      shufflePlayers(config.shufflePlayers), commanderRules(config.commanderRules),
      automateCardEffects(config.automateCardEffects), prereleaseEvent(config.prereleaseEvent), inactivityCounter(0),
      startTimeOfThisGame(0), secondsElapsed(0), firstGameStarted(false), turnOrderReversed(false),
      startTime(QDateTime::currentDateTime()), pingClock(nullptr),
      deckValidationStrategy(new Server_DefaultDeckValidationStrategy),
      lifecycleStrategy(new Server_DefaultLifecycleStrategy), matchResultStrategy(new Server_NullMatchResultStrategy),
      gameMutex()
{
    registerTurnHooks();
    if (prereleaseEvent) {
        lifecycleStrategy.reset(new Server_PrereleaseLobbyLifecycle);
        deckValidationStrategy.reset(new Server_PrereleaseDeckValidation(gameId));
    }
    currentReplay = new GameReplay;
    currentReplay->set_replay_id(room->getServer()->getDatabaseInterface()->getNextReplayId());

    connect(this, &Server_Game::sigStartGameIfReady, this, &Server_Game::doStartGameIfReady, Qt::QueuedConnection);

    getInfo(*currentReplay->mutable_game_info());

    if (room->getServer()->getGameShouldPing()) {
        pingClock = new QTimer(this);
        connect(pingClock, &QTimer::timeout, this, &Server_Game::pingClockTimeout);
        pingClock->start(1000);
    }
}

Server_Game::~Server_Game()
{
    flushGaps(QStringLiteral("shutdown")); // a live game still reports what it could not automate
    room->gamesLock.lockForWrite();
    gameMutex.lock();

    gameClosed = true;
    sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
    for (auto *participant : participants.values()) {
        room->getServer()->removePersistentPlayer(QString::fromStdString(participant->getUserInfo()->name()),
                                                  room->getId(), gameId, participant->getPlayerId());
        participant->prepareDestroy();
    }
    participants.clear();
    resolveHistory.clear();

    room->removeGame(this);
    delete creatorInfo;
    creatorInfo = nullptr;

    gameMutex.unlock();
    room->gamesLock.unlock();
    currentReplay->set_duration_seconds(secondsElapsed - startTimeOfThisGame);
    replayList.append(currentReplay);
    storeGameInformation();

    for (auto *replay : replayList) {
        delete replay;
    }
    replayList.clear();

    room = nullptr;
    currentReplay = nullptr;
    creatorInfo = nullptr;

    if (pingClock) {
        delete pingClock;
        pingClock = nullptr;
    }

    qDebug() << "Server_Game destructor: gameId=" << gameId;
    deleteLater();
}

void Server_Game::storeGameInformation()
{
    const ServerInfo_Game &gameInfo = replayList.first()->game_info();

    Event_ReplayAdded replayEvent;
    ServerInfo_ReplayMatch *replayMatchInfo = replayEvent.mutable_match_info();
    replayMatchInfo->set_game_id(gameInfo.game_id());
    replayMatchInfo->set_room_name(room->getName().toStdString());
    replayMatchInfo->set_time_started(QDateTime::currentDateTime().addSecs(-secondsElapsed).toSecsSinceEpoch());
    replayMatchInfo->set_length(secondsElapsed);
    replayMatchInfo->set_game_name(gameInfo.description());

    const QStringList &allGameTypes = room->getGameTypes();
    QStringList _gameTypes;
    for (int i = gameInfo.game_types_size() - 1; i >= 0; --i) {
        _gameTypes.append(allGameTypes[gameInfo.game_types(i)]);
    }

    for (const auto &playerName : allPlayersEver) {
        replayMatchInfo->add_player_names(playerName.toStdString());
    }

    for (int i = 0; i < replayList.size(); ++i) {
        ServerInfo_Replay *replayInfo = replayMatchInfo->add_replay_list();
        replayInfo->set_replay_id(replayList[i]->replay_id());
        replayInfo->set_replay_name(gameInfo.description());
        replayInfo->set_duration(replayList[i]->duration_seconds());
    }

    SessionEvent *sessionEvent = Server_ProtocolHandler::prepareSessionEvent(replayEvent);
    Server *server = room->getServer();
    server->clientsLock.lockForRead();
    for (auto userName : allPlayersEver + allSpectatorsEver) {
        Server_AbstractUserInterface *userHandler = server->findUser(userName);
        if (userHandler && server->getStoreReplaysEnabled()) {
            userHandler->sendProtocolItem(*sessionEvent);
        }
    }
    server->clientsLock.unlock();
    delete sessionEvent;

    if (server->getStoreReplaysEnabled()) {
        server->getDatabaseInterface()->storeGameInformation(room->getName(), _gameTypes, gameInfo, allPlayersEver,
                                                             allSpectatorsEver, replayList);
    }
}

void Server_Game::pingClockTimeout()
{
    QMutexLocker locker(&gameMutex);
    ++secondsElapsed;

    if (automateCardEffects && gapRecorderPtr && !gapRecorderPtr->empty()) {
        if (gapFlushDeadline < 0) {
            gapFlushDeadline = secondsElapsed + GAP_LIVE_FLUSH_DELAY_SECONDS;
        } else if (secondsElapsed >= gapFlushDeadline) {
            flushGaps(QStringLiteral("live"));
        }
    } else {
        gapFlushDeadline = -1;
    }

    GameEventStorage ges;
    ges.setGameEventContext(Context_PingChanged());

    if (pendingResolve && secondsElapsed >= pendingResolve->deadline) {
        closePrompt(Event_PromptClosed::TIMEOUT, QStringLiteral("nobody answered in time"), ges);
        openDeferredEnterPrompt(ges);
    }

    bool allPlayersInactive = true;
    int playerCount = 0;
    for (auto *participant : participants) {
        if (participant == nullptr) {
            continue;
        }

        if (!participant->isSpectator()) {
            ++playerCount;
        }

        if (participant->updatePingTime()) {
            Event_PlayerPropertiesChanged event;
            event.mutable_player_properties()->set_ping_seconds(participant->getPingTime());
            ges.enqueueGameEvent(event, participant->getPlayerId());
        }

        if ((participant->getPingTime() != -1) &&
            (!participant->isSpectator() || participant->getPlayerId() == hostId)) {
            allPlayersInactive = false;
        }
    }
    ges.sendToGame(this);

    const int maxTime = room->getServer()->getMaxGameInactivityTime();
    if (allPlayersInactive) {
        if (playerCount == 0 || ((maxTime > 0) && (++inactivityCounter >= maxTime))) {
            deleteLater();
        }
    } else {
        inactivityCounter = 0;
    }
}

int Server_Game::promptDeadline() const
{
    return secondsElapsed + qMax(1, room->getServer()->getPromptTimeoutSeconds());
}

void Server_Game::fillPrompt(ServerInfo_Prompt *out, const PendingResolve &pending, bool withOptions) const
{
    out->set_prompt_id(pending.promptId);
    out->set_kind(static_cast<ServerInfo_Prompt::Kind>(pending.spec.kind));
    out->set_caster_player_id(pending.casterId);
    out->set_responder_player_id(pending.responderId);
    out->set_source_card_id(pending.cardId);
    out->set_source_card_name(pending.cardName.toStdString());
    if (pending.spec.hidesAmounts && !withOptions) {
        // The text can name the amount too ("choose up to 3 cards").
        out->set_text("Making a choice that depends on hidden cards");
    } else {
        out->set_text(pending.spec.text.toStdString());
        out->set_min(pending.spec.min);
        out->set_max(pending.spec.max);
        out->set_total(pending.spec.kind == PromptSpec::Divide ? pending.spec.total : pending.spec.options.size());
    }
    out->set_seconds_left(qMax(0, pending.deadline - secondsElapsed));
    out->set_step(pending.spec.step);
    if (!withOptions) {
        return;
    }
    for (const PromptOption &o : pending.spec.options) {
        ServerInfo_Prompt::Option *option = out->add_options();
        option->set_label(o.label.toStdString());
        if (!o.group.isEmpty()) {
            option->set_group(o.group.toStdString());
        }
        option->set_player_id(o.playerId);
        if (pending.spec.kind == PromptSpec::Divide || pending.spec.kind == PromptSpec::PickAmounts) {
            option->set_suggested(o.suggested);
        }
        if (pending.spec.kind == PromptSpec::PickAmounts) {
            option->set_max(o.max);
        }
        if (o.cardId >= 0) {
            option->set_zone_name(o.zoneName.toStdString());
            option->set_card_id(o.cardId);
            Server_AbstractPlayer *owner = getPlayers().value(o.playerId, nullptr);
            Server_CardZone *zone = owner ? owner->getZones().value(o.zoneName) : nullptr;
            if (Server_Card *card = zone ? zone->getCard(o.cardId) : nullptr) {
                card->getInfo(option->mutable_card());
            }
        }
    }
}

void Server_Game::openPrompt(const PendingResolve &pending, GameEventStorage &ges)
{
    pendingResolve = pending;
    // The hand goes out before the question, so the chooser has seen every card (not only the legal picks).
    if (auto *owner = getPlayers().value(pending.spec.shownHandOf, nullptr)) {
        if (Server_CardZone *hand = owner->getZones().value(ZoneNames::HAND)) {
            effectsupport::showHand(owner, hand, pending.spec.shownCardIds, pending.spec.shownToAll,
                                    pending.responderId, ges);
        }
    }
    Event_PromptRequest full;
    fillPrompt(full.mutable_prompt(), pending, true);
    Event_PromptRequest stripped;
    fillPrompt(stripped.mutable_prompt(), pending, false);
    ges.enqueueGameEvent(full, pending.casterId, GameEventStorageItem::SendToPrivate, pending.responderId);
    ges.enqueueGameEvent(stripped, pending.casterId, GameEventStorageItem::SendToOthers);
}

void Server_Game::closePrompt(int reason, const QString &why, GameEventStorage &ges)
{
    if (!pendingResolve) {
        return;
    }
    const PendingResolve pending = *pendingResolve;
    pendingResolve.reset();
    Event_PromptClosed closed;
    closed.set_prompt_id(pending.promptId);
    closed.set_reason(static_cast<Event_PromptClosed::Reason>(reason));
    ges.enqueueGameEvent(closed, pending.casterId);
    if (!why.isEmpty()) {
        if (reason == Event_PromptClosed::STALE) {
            // GAP-LOG-3: an answer the board no longer fits; the effect is left to the players
            gaplog::recordGap(this, QStringLiteral("refused:prompt-stale"), pending.cardName, {}, {}, why,
                              QStringLiteral("prompt"));
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
        notice.set_card_name(pending.cardName.toStdString());
        notice.set_reason(why.toStdString());
        ges.enqueueGameEvent(notice, pending.casterId);
    }
    // KW-MADNESS: an unanswered question puts the card into the graveyard (an answer handles its own outcome).
    if (pending.madness && reason != Event_PromptClosed::ANSWERED) {
        if (auto *owner = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr))) {
            owner->madnessToGraveyard(pending.cardId, ges);
        }
    }
    // KW-CREW-COST: the Crew cost was never paid, so the activation did not happen: the ability leaves the stack.
    if (pending.crewNeeded >= 0 && (reason == Event_PromptClosed::CANCELLED || reason == Event_PromptClosed::TIMEOUT ||
                                    reason == Event_PromptClosed::STALE)) {
        auto *activator = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
        Server_CardZone *stackZone = activator ? activator->getZones().value(ZoneNames::STACK) : nullptr;
        Server_CardZone *graveZone = activator ? activator->getZones().value(ZoneNames::GRAVE) : nullptr;
        if (stackZone && graveZone && stackZone->getCard(pending.cardId)) {
            CardToMove move;
            move.set_card_id(pending.cardId);
            mutators::moveCard(activator, ges, stackZone, {&move}, graveZone, 0, 0);
        }
    }
    // PROMPT-AFTER: a question that showed the cards about to be drawn is not simply forgotten.
    if (pending.revealsDraw && (reason == Event_PromptClosed::CANCELLED || reason == Event_PromptClosed::TIMEOUT ||
                                reason == Event_PromptClosed::STALE)) {
        auto *caster = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
        if (caster) {
            caster->drawThenManual(pending, why, ges);
        }
    }
}

void Server_Game::cancelPromptFor(int playerId, GameEventStorage &ges)
{
    if (pendingResolve && (pendingResolve->casterId == playerId || pendingResolve->responderId == playerId)) {
        closePrompt(Event_PromptClosed::CANCELLED, QStringLiteral("the player left the game"), ges);
    }
}

QMap<int, Server_AbstractPlayer *> Server_Game::getPlayers() const // copies pointers to new map
{
    QMap<int, Server_AbstractPlayer *> players;
    QMutexLocker locker(&gameMutex);
    for (int id : participants.keys()) {
        auto *participant = participants[id];
        if (!participant->isSpectator()) {
            players[id] = static_cast<Server_AbstractPlayer *>(participant);
        }
    }
    return players;
}

Server_AbstractPlayer *Server_Game::getPlayer(int id) const
{
    auto *participant = participants.value(id);
    if (participant && !participant->isSpectator()) {
        return static_cast<Server_AbstractPlayer *>(participant);
    } else {
        return nullptr;
    }
}

int Server_Game::getPlayerCount() const
{
    return participants.size() - getSpectatorCount();
}

int Server_Game::getCardsInGame() const
{
    QMutexLocker locker(&gameMutex);

    int result = 0;
    for (auto *player : getPlayers()) {
        result += player->getCardCount();
    }
    return result;
}

int Server_Game::getSpectatorCount() const
{
    QMutexLocker locker(&gameMutex);

    int result = 0;
    for (Server_AbstractParticipant *participant : participants.values()) {
        if (participant->isSpectator()) {
            ++result;
        }
    }
    return result;
}

QList<Server_AbstractParticipant *> Server_Game::getParticipantsInSeatOrder() const
{
    // Players in seat order first (fall back to id order for seats predating
    // seatOrder), then spectators. Player ids are stable; only the ordering
    // changes on shuffle/reorder.
    QList<Server_AbstractParticipant *> ordered;
    ordered.reserve(participants.size());
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator() && !ordered.contains(participant)) {
            ordered.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !ordered.contains(participant)) {
            ordered.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            ordered.append(participant);
        }
    }
    return ordered;
}

void Server_Game::fillRulesGameState(Event_GameStateChanged &event,
                                     const Server_AbstractParticipant *recipient,
                                     bool omniscient) const
{
    event.set_turn_order_reversed(turnOrderReversed);
    event.set_turn_number(turnNumber);
    // The extra turns still to come, next first, and one entry per turn a player will skip.
    for (int i = extraTurnQueue.size() - 1; i >= 0; --i) {
        event.add_extra_turn_players(extraTurnQueue.at(i));
    }
    for (auto it = turnsToSkip.constBegin(); it != turnsToSkip.constEnd(); ++it) {
        for (int n = 0; n < it.value(); ++n) {
            event.add_skip_turn_players(it.key());
        }
    }
    for (const ExtraPhaseEntry &entry : extraPhaseQueue) {
        for (int n = 0; n < entry.remaining; ++n) {
            event.add_extra_phases(entry.startPhase);
        }
    }
    for (const StackRef &ref : stackOrder) {
        StackEntry *entry = event.add_stack_order();
        entry->set_player_id(ref.playerId);
        entry->set_card_id(ref.cardId);
    }
    if (hasResolveHistory()) {
        const ResolveRecord &last = lastResolveRecord();
        event.set_last_resolve_card_name(last.spellName.toStdString());
        event.set_last_resolve_player_id(last.casterPlayerId);
    }
    if (pendingResolve) {
        fillPrompt(event.mutable_pending_prompt(), *pendingResolve,
                   omniscient || (recipient && recipient->getPlayerId() == pendingResolve->responderId));
    }
    combatState.fillInfo(event.mutable_combat());
    if (recipient && getPhaseStops(recipient->getPlayerId()) != 0) {
        event.set_phase_stops(getPhaseStops(recipient->getPlayerId()));
    }
    if (automateCardEffects && (!effectStatics.isEmpty() || !endStepDuties.isEmpty() || !getEotBuffs().isEmpty())) {
        if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
            for (const QString &effectText :
                 serverrules::effectDescriptions(const_cast<Server_Game *>(this), *library)) {
                event.add_effect_statics(effectText.toStdString());
            }
        }
    }
}

Event_GameStateChanged Server_Game::createGameStateChangedEvent(Server_AbstractParticipant *recipient,
                                                                bool omniscient,
                                                                bool withUserInfo) const
{
    Event_GameStateChanged event;

    event.set_seconds_elapsed(secondsElapsed);
    if (gameStarted) {
        event.set_game_started(true);
        event.set_active_player_id(activePlayer >= 0 ? activePlayer : 0);
        event.set_active_phase(activePhase >= 0 ? activePhase : 0);
    } else {
        event.set_game_started(false);
    }
    fillRulesGameState(event, recipient, omniscient);

    // Emit the player list in seat order so every client (including old ones
    // that ignore Event_PlayerOrderChanged) sees the current seating. Player
    // ids are stable; only this ordering changes on shuffle/reorder.
    QList<Server_AbstractParticipant *> ordered = getParticipantsInSeatOrder();
    for (Server_AbstractParticipant *participant : ordered) {
        participant->getInfo(event.add_player_list(), recipient, omniscient, withUserInfo);
    }

    if (recipient != nullptr) {
        event.set_local_player_id(recipient->getPlayerId());
    }

    return event;
}

void Server_Game::sendGameStateToPlayers()
{
    // game state information for replay and omniscient spectators
    Event_GameStateChanged omniscientEvent = createGameStateChangedEvent(nullptr, true, true);

    GameEventContainer *replayCont = prepareGameEvent(omniscientEvent, -1);
    replayCont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
    replayCont->clear_game_id();
    currentReplay->add_event_list()->CopyFrom(*replayCont);
    delete replayCont;

    // If spectators are not omniscient, we need an additional createGameStateChangedEvent call, otherwise we can use
    // the data we used for the replay. All spectators are equal, so we don't need to make a createGameStateChangedEvent
    // call for each one.
    Event_GameStateChanged spectatorNormalEvent = createGameStateChangedEvent(nullptr, false, true);

    // send game state info to clients according to their role in the game
    for (auto *participant : participants.values()) {
        GameEventContainer *gec;
        if (participant->isSpectator()) {
            if (spectatorsSeeEverything || participant->isJudge()) {
                gec = prepareGameEvent(omniscientEvent, -1);
            } else {
                gec = prepareGameEvent(spectatorNormalEvent, -1);
            }
        } else {
            Event_GameStateChanged event = createGameStateChangedEvent(participant, participant->isJudge(), true);

            gec = prepareGameEvent(event, -1);
        }
        participant->sendGameEvent(*gec);
        delete gec;
    }
}

void Server_Game::doStartGameIfReady(bool forceStartGame)
{
    deferredEnterPrompts.clear(); // none carries over into a new game
    Server_DatabaseInterface *databaseInterface = room->getServer()->getDatabaseInterface();
    QMutexLocker locker(&gameMutex);

    if (getPlayerCount() < maxPlayers && !forceStartGame) {
        return;
    }

    auto players = getPlayers();
    for (auto *player : players.values()) {
        if (!player->getReadyStart()) {
            if (forceStartGame) {
                // Player is not ready to start, so kick them
                //! \todo Move them to Spectators instead.
                kickParticipant(player->getPlayerId());
            } else {
                return;
            }
        }
    }

    // Only actual starts are timed. The early returns above are no-ops.
    QElapsedTimer startupTimer;
    startupTimer.start();
    players = getPlayers(); // players could have been kicked, get new list of players
    if (lifecycleStrategy->onGameStarting(this) == Server_GameLifecycleStrategy::StartAction::Handled) {
        locker.unlock();
        return;
    }

    if (shufflePlayers && players.size() > 1) {
        shufflePlayerSeats();
        players = getPlayers();
    }

    for (Server_AbstractPlayer *player : players.values()) {
        player->setupZones();
    }
    if (commanderRules) {
        linkCommanderDamageCounters();
    }

    gameStarted = true;
    for (auto *player : players.values()) {
        player->setConceded(false);
        player->setReadyStart(false);
    }

    if (firstGameStarted) {
        currentReplay->set_duration_seconds(secondsElapsed - startTimeOfThisGame);
        replayList.append(currentReplay);
        currentReplay = new GameReplay;
        currentReplay->set_replay_id(databaseInterface->getNextReplayId());
        ServerInfo_Game *gameInfo = currentReplay->mutable_game_info();
        getInfo(*gameInfo);
        gameInfo->set_started(false);

        Event_GameStateChanged omniscientEvent = createGameStateChangedEvent(nullptr, true, true);

        GameEventContainer *replayCont = prepareGameEvent(omniscientEvent, -1);
        replayCont->set_seconds_elapsed(0);
        replayCont->clear_game_id();
        currentReplay->add_event_list()->CopyFrom(*replayCont);
        delete replayCont;

        startTimeOfThisGame = secondsElapsed;
    } else {
        firstGameStarted = true;
    }

    sendGameStateToPlayers();

    activePlayer = -1;
    turnNumber = 0;
    rolledFirstPlayer = -1;
    extraTurnQueue.clear();
    turnsToSkip.clear();
    phaseSkips.clear();
    lastRegularTurnPlayer = -1;
    // Commander games and prerelease matches roll a d20 for the first turn (webatrice#291).
    if ((commanderRules || prereleaseEventId >= 0) && players.size() > 1) {
        QList<int> seated;
        for (int id : seatOrder) {
            if (players.contains(id)) {
                seated.append(id);
            }
        }
        for (int id : players.keys()) {
            if (!seated.contains(id)) {
                seated.append(id);
            }
        }
        GameEventStorage ges;
        rolledFirstPlayer = rollForFirstPlayer(seated, ges);
        ges.sendToGame(this);
    }
    monarchId = -1;
    initiativeId = -1;
    pendingDesignations.clear();
    citysBlessingHolders.clear();
    resolveHistory.clear();
    combat::discard(this);
    nextTurn();
    room->getServer()->observeGameStartDurationMs(startupTimer.nsecsElapsed() / 1000000);

    locker.unlock();

    ServerInfo_Game gameInfo;
    gameInfo.set_room_id(room->getId());
    gameInfo.set_game_id(gameId);
    gameInfo.set_started(true);
    emit gameInfoChanged(gameInfo);
}

void Server_Game::startGameIfReady(bool forceStartGame)
{
    emit sigStartGameIfReady(forceStartGame);
}

void Server_Game::linkCommanderDamageCounters()
{
    // Each player gets a damage counter for every opposing commander seeded from a deck banner.
    // Runs once every player's setupZones() has seeded its commanders.
    const QList<Server_AbstractPlayer *> allPlayers = getPlayers().values();
    for (Server_AbstractPlayer *ownerBase : allPlayers) {
        auto *owner = qobject_cast<Server_Player *>(ownerBase);
        if (!owner) {
            continue;
        }
        for (const Server_Card *commander : owner->getCommanders()) {
            for (Server_AbstractPlayer *victimBase : allPlayers) {
                auto *victim = qobject_cast<Server_Player *>(victimBase);
                if (victim && victim != owner) {
                    victim->addCommanderDamageCounter(commander, owner, nullptr);
                }
            }
        }
    }
}

void Server_Game::shufflePlayerSeats()
{
    QMutexLocker locker(&gameMutex);

    // Collect players in current seat order (fall back to id order for seats
    // predating seatOrder). Spectators keep their seats.
    QList<Server_AbstractParticipant *> players;
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator()) {
            players.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !players.contains(participant)) {
            players.append(participant);
        }
    }
    QList<Server_AbstractParticipant *> spectators;
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            spectators.append(participant);
        }
    }

    // Fisher-Yates shuffle of the players.
    QList<Server_AbstractParticipant *> shuffledPlayers;
    while (!players.isEmpty()) {
        const int index = rng->rand(0, players.size() - 1);
        shuffledPlayers.append(players.takeAt(index));
    }

    reseatPlayers(shuffledPlayers + spectators, true);
}

void Server_Game::reorderPlayerSeats(const QList<QString> &orderedNames)
{
    QMutexLocker locker(&gameMutex);

    // Collect players in current seat order (fall back to id order for seats
    // predating seatOrder). Spectators keep their seats.
    QList<Server_AbstractParticipant *> players;
    for (int id : seatOrder) {
        auto *participant = participants.value(id, nullptr);
        if (participant && !participant->isSpectator()) {
            players.append(participant);
        }
    }
    for (auto *participant : participants.values()) {
        if (!participant->isSpectator() && !players.contains(participant)) {
            players.append(participant);
        }
    }
    QList<Server_AbstractParticipant *> spectators;
    for (auto *participant : participants.values()) {
        if (participant->isSpectator()) {
            spectators.append(participant);
        }
    }

    // Order the players according to the given names, appending any player that
    // was not listed (should not happen) in their current seat order.
    QList<Server_AbstractParticipant *> orderedPlayers;
    QSet<Server_AbstractParticipant *> placed;
    for (const QString &name : orderedNames) {
        for (auto *participant : players) {
            if (!placed.contains(participant) && (QString::fromStdString(participant->getUserInfo()->name()) == name)) {
                orderedPlayers.append(participant);
                placed.insert(participant);
                break;
            }
        }
    }
    for (auto *participant : players) {
        if (!placed.contains(participant)) {
            orderedPlayers.append(participant);
        }
    }

    reseatPlayers(orderedPlayers + spectators, false);
}

void Server_Game::reseatPlayers(const QList<Server_AbstractParticipant *> &orderedParticipants, bool randomized)
{
    QMutexLocker locker(&gameMutex);

    // Keep player ids stable and only reorder the seating/turn order. Changing
    // ids would break old clients (stale localPlayerId from Event_GameJoined
    // duplicates their own seat as an opponent), invalidate the home-server
    // per-user game/seat mapping used for ISL command routing, and orphan the
    // host id. All of those maps stay valid because ids never change here.
    // The current host therefore keeps its id and needs no re-key tracking.
    seatOrder.clear();
    seatHistory.clear();
    for (auto *participant : orderedParticipants) {
        if (!participant->isSpectator()) {
            seatOrder.append(participant->getPlayerId());
        }
    }

    // Broadcast the new seating order so that every client can display it.
    Event_PlayerOrderChanged event;
    for (auto *participant : orderedParticipants) {
        if (!participant->isSpectator()) {
            event.add_player_names(QString::fromStdString(participant->getUserInfo()->name()).toStdString());
        }
    }
    event.set_randomized(randomized);
    sendGameEventContainer(prepareGameEvent(event, -1));
}

QByteArray Server_Game::gapSalt() const
{
    return room && room->getServer() ? room->getServer()->getGapSalt() : QByteArray();
}

void Server_Game::flushGaps(const QString &reason)
{
    gapFlushDeadline = -1;
    if (!automateCardEffects || !gapRecorderPtr) {
        return;
    }
    gapRecorderPtr->flush(room && room->getServer() ? room->getServer()->getGapSink() : nullptr, reason);
}

void Server_Game::stopGameIfFinished()
{
    QMutexLocker locker(&gameMutex);

    int playing = 0;
    Server_AbstractPlayer *lastPlayer = nullptr;
    auto players = getPlayers();
    for (auto *player : players.values()) {
        if (!player->getConceded()) {
            ++playing;
            lastPlayer = player;
        }
    }
    if (playing > 1) {
        return;
    }

    const bool wasStarted = gameStarted;
    drawOfferedBy = -1;
    flushGaps(QStringLiteral("ended"));
    gameStarted = false;
    monarchId = -1;
    initiativeId = -1;
    pendingDesignations.clear();
    citysBlessingHolders.clear();
    resolveHistory.clear();
    combat::discard(this);

    for (auto *player : players.values()) {
        player->clearZones();
        player->setConceded(false);
    }

    sendGameStateToPlayers();

    // Only a game that was played counts toward a match (a player leaving between games doesn't).
    bool matchDecided = wasStarted && matchResultStrategy->onGameFinished(this, playing, lastPlayer);
    if (matchDecided) {
        locker.unlock();

        sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
        gameClosed = true;
        deleteLater();
        return;
    }

    locker.unlock();

    ServerInfo_Game gameInfo;
    gameInfo.set_room_id(room->getId());
    gameInfo.set_game_id(gameId);
    gameInfo.set_started(false);
    emit gameInfoChanged(gameInfo);
}

Response::ResponseCode Server_Game::checkJoin(ServerInfo_User *user,
                                              const QString &_password,
                                              const GameRoleInfo &roleInfo,
                                              bool overrideRestrictions)
{
    Server_DatabaseInterface *databaseInterface = room->getServer()->getDatabaseInterface();
    for (auto *participant : participants.values()) {
        if (participant->getUserInfo()->name() == user->name()) {
            return Response::RespContextError;
        }
    }

    // join_as_judge grants referee tools, so it requires the judge flag itself; the staff
    // override below deliberately does not grant it.
    if (roleInfo.isJudge && !(user->user_level() & ServerInfo_User::IsJudge)) {
        return Response::RespUserLevelTooLow;
    }

    // Moderators and judges may skip the game's entry restrictions, but only when the
    // request opts in. Seat limits below are never overridden.
    const bool isStaff = user->user_level() & (ServerInfo_User::IsModerator | ServerInfo_User::IsJudge);
    const bool staffOverridesRestrictions = overrideRestrictions && isStaff;

    if (!staffOverridesRestrictions) {
        const bool passwordNotRequired = roleInfo.isSpectator && !spectatorsNeedPassword;
        if (_password != password && !passwordNotRequired) {
            return Response::RespWrongPassword;
        }

        const bool isRegistered = user->user_level() & ServerInfo_User::IsRegistered;
        if (onlyRegistered && !isRegistered) {
            return Response::RespUserLevelTooLow;
        }

        const bool isCreator = user->name() == creatorInfo->name();
        if (onlyBuddies && !isCreator &&
            !databaseInterface->isInBuddyList(QString::fromStdString(creatorInfo->name()),
                                              QString::fromStdString(user->name()))) {
            return Response::RespOnlyBuddies;
        }

        if (databaseInterface->isInIgnoreList(QString::fromStdString(creatorInfo->name()),
                                              QString::fromStdString(user->name()))) {
            return Response::RespInIgnoreList;
        }

        if (roleInfo.isSpectator && !spectatorsAllowed) {
            return Response::RespSpectatorsNotAllowed;
        }
    }
    // A prerelease match seats only its two paired players; no override.
    if (!roleInfo.isSpectator && !reservedPlayers.isEmpty() &&
        !reservedPlayers.contains(QString::fromStdString(user->name()))) {
        return Response::RespContextError;
    }
    if (!roleInfo.isSpectator && (gameStarted || (getPlayerCount() >= getMaxPlayers()))) {
        return Response::RespGameFull;
    }

    return Response::RespOk;
}

bool Server_Game::containsUser(const QString &userName) const
{
    QMutexLocker locker(&gameMutex);

    for (auto *participant : participants.values()) {
        if (participant->getUserInfo()->name() == userName.toStdString()) {
            return true;
        }
    }
    return false;
}

void Server_Game::addPlayer(Server_AbstractUserInterface *userInterface,
                            ResponseContainer &rc,
                            const GameRoleInfo &roleInfo,
                            bool broadcastUpdate)
{
    QMutexLocker locker(&gameMutex);

    Server_AbstractParticipant *newParticipant;
    if (roleInfo.isSpectator) {
        newParticipant = new Server_Spectator(this, nextPlayerId++, userInterface->copyUserInfo(true, true, true),
                                              roleInfo.isJudge, userInterface);
    } else {
        newParticipant = new Server_Player(this, nextPlayerId++, userInterface->copyUserInfo(true, true, true),
                                           roleInfo.isJudge, userInterface);
    }

    newParticipant->moveToThread(thread());

    Event_Join joinEvent;
    newParticipant->getProperties(*joinEvent.mutable_player_properties(), true);
    sendGameEventContainer(prepareGameEvent(joinEvent, -1));

    const QString playerName = QString::fromStdString(newParticipant->getUserInfo()->name());
    participants.insert(newParticipant->getPlayerId(), newParticipant);
    if (roleInfo.isSpectator) {
        allSpectatorsEver.insert(playerName);
    } else {
        allPlayersEver.insert(playerName);
        seatOrder.append(newParticipant->getPlayerId());

        // if the original creator of the game joins, give them host status back
        //! \todo Transferring host to spectators has side effects.
        if (newParticipant->getUserInfo()->name() == creatorInfo->name()) {
            hostId = newParticipant->getPlayerId();
            sendGameEventContainer(prepareGameEvent(Event_GameHostChanged(), hostId));
        }
    }

    if (broadcastUpdate) {
        ServerInfo_Game gameInfo;
        getInfo(gameInfo);
        emit gameInfoChanged(gameInfo);
    }

    if (!roleInfo.isSpectator) {
        room->getServer()->addPersistentPlayer(playerName, room->getId(), gameId, newParticipant->getPlayerId());
    }

    userInterface->playerAddedToGame(gameId, room->getId(), newParticipant->getPlayerId());

    createGameJoinedEvent(newParticipant, rc, false);
}

void Server_Game::captureEventCardFacts(TriggerEvent &event) const
{
    if (event.facts.typesKnown || event.facts.powerKnown || event.facts.cmcKnown || event.faceDown) {
        return;
    }
    if (!rules::triggerScopeFor(event.kind).hasTriggeredCardFacts ||
        event.kind == rules::TriggerSpec::Event::ZoneChanged || event.kind == rules::TriggerSpec::Event::SpellCast) {
        return; // a hidden move stays hidden; a cast spell carries its own SpellFacts
    }
    const auto *card = qobject_cast<const Server_Card *>(event.subject.data());
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (card && library && !card->getFaceDown()) {
        event.facts = serverrules::factsOf(*library, card, true);
    }
}

void Server_Game::noteEntered(QObject *card)
{
    noteCardEvent(rules::TriggerSpec::Event::Entered, card);
    noteDoorUnlocked(card); // a Room cast as one half enters with that door unlocked
}

void Server_Game::noteDoorUnlocked(QObject *cardObject)
{
    auto *card = qobject_cast<Server_Card *>(cardObject);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!automateCardEffects || !library || !zone || zone->getName() != ZoneNames::TABLE || card->getFaceDown() ||
        card->isOfferedTrigger() || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() ||
        card->getActiveFace().isEmpty() || card->getUnlockedDoors().contains(card->getActiveFace())) {
        return;
    }
    const auto lookup = library->find(card->getName());
    if (!lookup || !lookup.script->isSplit()) {
        return;
    }
    const int face = lookup.script->faceIndex(card->getActiveFace());
    if (face < 0 || !lookup.script->faces[face].types.split(QLatin1Char(' ')).contains(QStringLiteral("Room"))) {
        return;
    }
    QStringList doors = card->getUnlockedDoors();
    doors.append(card->getActiveFace());
    card->setUnlockedDoors(doors);
    noteCardEvent(rules::TriggerSpec::Event::DoorUnlocked, card);
}

void Server_Game::noteTransformed(QObject *cardObject, const QString &oldFace)
{
    auto *card = qobject_cast<Server_Card *>(cardObject);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!automateCardEffects || !library || !zone || zone->getName() != ZoneNames::TABLE || card->getFaceDown() ||
        card->isOfferedTrigger() || !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty() ||
        card->getDestroyOnZoneChange()) {
        return;
    }
    const auto lookup = library->find(card->getName());
    if (!lookup) {
        return;
    }
    const rules::FaceLayout layout = rules::FaceLayout::of(*lookup.script);
    if (!layout.doubleFaced) {
        return;
    }
    const auto faceOf = [&](const QString &face) { return face.isEmpty() ? layout.faceNames.value(0) : face; };
    if (faceOf(oldFace) == faceOf(card->getActiveFace())) {
        return;
    }
    noteCardEvent(rules::TriggerSpec::Event::Transformed, card);
}

void Server_Game::noteCardEvent(rules::TriggerSpec::Event kind,
                                QObject *card,
                                int sourceControllerId,
                                QObject *sourceCard,
                                const QString &originZone,
                                const QString &counterType,
                                int amount)
{
    TriggerEvent event;
    event.kind = kind;
    event.eventAmount = amount;
    event.originZone = originZone;
    event.counterType = counterType;
    event.sourceCard = sourceCard;
    event.sourceControllerId = sourceControllerId;
    event.subject = card;
    if (const auto *c = qobject_cast<const Server_Card *>(card)) {
        event.subjectZoneChanges = c->getZoneChanges();
        event.name = c->getName();
        event.activeFace = c->getActiveFace();
        event.providerId = c->getProviderId();
        event.faceDown = c->getFaceDown();
        event.token = c->getDestroyOnZoneChange();
        if (const Server_CardZone *zone = c->getZone()) {
            event.controllerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        }
    }
    noteTriggerEvent(event);
}

void Server_Game::noteSpellTargeted(Server_Card *spell,
                                    Server_ArrowTarget *target,
                                    const QList<Server_ArrowTarget *> &priorTargets)
{
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    const Server_CardZone *stack = spell ? spell->getZone() : nullptr;
    auto *caster = stack ? qobject_cast<Server_Player *>(stack->getPlayer()) : nullptr;
    const QString &origin = spell ? spell->getCastFromZone() : QString();
    // The same spells the cast event covers: cast from the caster's own hand or command zone, face up, not an offer.
    if (!automateCardEffects || !library || !caster || stack->getName() != ZoneNames::STACK ||
        (origin != ZoneNames::HAND && origin != ZoneNames::COMMAND) || spell->getFaceDown() ||
        spell->getDestroyOnZoneChange() || spell->isOfferedTrigger()) {
        return;
    }
    auto record = [&](Server_ArrowTarget *item, SpellTargetRecord &out) {
        if (auto *player = qobject_cast<Server_AbstractPlayer *>(item)) {
            out.isPlayer = true;
            out.playerId = player->getPlayerId();
            return true;
        }
        auto *card = qobject_cast<Server_Card *>(item);
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        // Only permanents are judged (inZoneBattlefield); a target anywhere else leaves the trigger manual.
        if (!card || !zone || zone->getName() != ZoneNames::TABLE || card->isOfferedTrigger()) {
            return false;
        }
        out.card = card;
        out.controllerId = zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
        out.facts = serverrules::factsOf(*library, card, out.controllerId == caster->getPlayerId());
        return true;
    };
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::SpellCast;
    event.spellTargetEvent = true;
    if (!record(target, event.target)) {
        return;
    }
    // Nothing says when a caster is done choosing, so "only target" is known just for a spell that can take one at most.
    if (priorTargets.isEmpty()) {
        const serverrules::FaceChoice choice = serverrules::chooseFace(*library, spell);
        event.spellOnlyTarget = choice && rules::spellTakesOneTarget(choice.script->faces[choice.face]);
    }
    for (Server_ArrowTarget *prior : priorTargets) {
        SpellTargetRecord earlier;
        if (record(prior, earlier)) {
            event.priorTargets.append(earlier);
        }
    }
    event.subject = spell;
    event.name = spell->getName();
    event.activeFace = spell->getActiveFace();
    event.providerId = spell->getProviderId();
    event.controllerId = caster->getPlayerId();
    event.turnPlayerId = getActivePlayer();
    event.spell = serverrules::spellFactsOf(*library, spell, true);
    event.eventCmc = event.spell.card.cmcKnown ? event.spell.card.cmc : -1;
    noteTriggerEvent(event);
}

void Server_Game::noteDiscard(QObject *card, int playerId)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !c || c->isOfferedTrigger()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Discarded;
    event.subject = card;
    event.name = c->getName();
    event.activeFace = c->getActiveFace();
    event.providerId = c->getProviderId();
    event.faceDown = c->getFaceDown();
    event.token = c->getDestroyOnZoneChange();
    event.controllerId = playerId; // the discarder, who owns the card
    event.ownerId = playerId;
    event.turnPlayerId = activePlayer;
    if (library) {
        event.facts = serverrules::factsOf(*library, c, false, false);
    }
    noteTriggerEvent(event);

    // DiscardedAll: the cards one player discards in one command are one batch.
    ZoneBatchCard entry;
    entry.card = card;
    entry.name = event.name;
    entry.activeFace = event.activeFace;
    entry.providerId = event.providerId;
    entry.facts = event.facts;
    entry.controllerId = playerId;
    entry.ownerId = playerId;
    for (TriggerEvent &pending : pendingTriggerEvents) {
        if (pending.kind == rules::TriggerSpec::Event::DiscardedAll && pending.controllerId == playerId) {
            pending.batch.append(entry);
            return;
        }
    }
    TriggerEvent all;
    all.kind = rules::TriggerSpec::Event::DiscardedAll;
    all.controllerId = playerId;
    all.ownerId = playerId;
    all.turnPlayerId = activePlayer;
    all.batch.append(entry);
    noteTriggerEvent(all);
}

void Server_Game::noteSacrificed(QObject *card, int controllerId)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !c || !library || c->isOfferedTrigger() || c->getFaceDown()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Sacrificed;
    event.subject = card;
    event.name = c->getName();
    event.activeFace = c->getActiveFace();
    event.providerId = c->getProviderId();
    event.token = c->getDestroyOnZoneChange();
    event.controllerId = controllerId; // the sacrificer, who controls it
    event.ownerId = -1;
    event.turnPlayerId = activePlayer;
    event.facts = serverrules::factsOf(*library, c, true, true);
    noteTriggerEvent(event);
}

void Server_Game::noteTappedForMana(QObject *card, int playerId, const QString &produced)
{
    const auto *c = qobject_cast<const Server_Card *>(card);
    if (!automateCardEffects || !c || c->isOfferedTrigger() || c->getFaceDown()) {
        return;
    }
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::TapsForMana;
    event.subject = card;
    event.name = c->getName();
    event.activeFace = c->getActiveFace();
    event.providerId = c->getProviderId();
    event.controllerId = playerId;
    event.produced = produced;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

rules::TurnHistory &Server_Game::editTurnHistory()
{
    if (turnHistory.use_count() > 1) {
        turnHistory = std::make_shared<rules::TurnHistory>(*turnHistory); // someone holds a snapshot
    }
    return *turnHistory;
}

void Server_Game::noteLifeGained(int playerId, int amount)
{
    if (automateCardEffects && amount > 0) {
        editTurnHistory().lifeGained[playerId] += amount;
    }
}

void Server_Game::noteCardsDrawn(int playerId, int count, bool undo)
{
    if (!automateCardEffects || count <= 0) {
        return;
    }
    int &drawn = editTurnHistory().drawn[playerId];
    drawn = undo ? qMax(0, drawn - count) : drawn + count;
}

void Server_Game::noteSacrificed(int playerId, int ownerId, const rules::CardFacts &facts)
{
    if (!automateCardEffects) {
        return;
    }
    rules::TurnSacrifice sac;
    sac.playerId = playerId;
    sac.ownerId = ownerId;
    sac.facts = facts;
    editTurnHistory().addSacrifice(sac);
}

void Server_Game::noteCardEntered(const QObject *card, const QString &from)
{
    // ATEOT-LEFT: a permanent that left the battlefield is a new object when it comes back (the card keeps its id and
    // pointer within one player's zones), so the end-step duties made for it are dropped here, where every move to
    // another zone is noted. A move between two battlefields (a change of controller) is not noted, so its duty stays.
    if (from == ZoneNames::TABLE) {
        for (int i = endStepDuties.size() - 1; i >= 0; --i) {
            if (endStepDuties[i].card == card) {
                const EndStepDuty duty = endStepDuties.takeAt(i);
                if (duty.source == QLatin1String(UNEARTH_DUTY)) {
                    departedUnearths.append(duty); // an undo may bring the same object back
                }
            }
        }
    }
    if (automateCardEffects) {
        editTurnHistory().entered.insert(reinterpret_cast<quintptr>(card), from);
    }
}

void Server_Game::noteTokenCreated(const Server_Card *card, const QString &zoneName, int playerId)
{
    const rules::CardScriptLibrary *library = room ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!automateCardEffects || !card->getDestroyOnZoneChange() || card->isOfferedTrigger() ||
        card->isOfferedAbility()) {
        return;
    }
    rules::TurnMove move; // from stays empty: a created token comes from no zone
    move.to = zoneName;
    move.controllerId = playerId;
    move.ownerId = playerId;
    if (library && !card->getFaceDown()) {
        move.facts = serverrules::factsOf(*library, card, true);
    }
    move.facts.tokenKnown = true;
    move.facts.isToken = true;
    move.token = {reinterpret_cast<quintptr>(card), card->getZoneChanges()}; // see refreshTokenMove
    editTurnHistory().addMove(move);
}

void Server_Game::recordTurnHistory(const TriggerEvent &event)
{
    if (!automateCardEffects) {
        return;
    }
    switch (event.kind) {
        case rules::TriggerSpec::Event::LifeGained:
            if (event.eventAmount > 0) {
                editTurnHistory().lifeGained[event.controllerId] += event.eventAmount;
            }
            break;
        case rules::TriggerSpec::Event::LifeLost:
            if (event.eventAmount > 0) {
                editTurnHistory().lifeLost[event.controllerId] += event.eventAmount;
            }
            break;
        case rules::TriggerSpec::Event::Attacks:
            ++editTurnHistory().attackersDeclared[event.controllerId];
            break;
        case rules::TriggerSpec::Event::Discarded:
            ++editTurnHistory().discarded[event.controllerId];
            break;
        case rules::TriggerSpec::Event::SpellCast: {
            if (event.spellTargetEvent) {
                break; // a target chosen for a spell already counted when it was cast
            }
            rules::TurnCast cast;
            cast.casterId = event.controllerId;
            cast.spell = event.spell;
            editTurnHistory().addCast(cast);
            break;
        }
        case rules::TriggerSpec::Event::ZoneChanged: {
            rules::TurnMove move;
            move.from = event.originZone;
            move.to = event.destinationZone;
            move.controllerId = event.controllerId;
            move.ownerId = event.ownerId;
            move.facts = event.facts; // typesKnown is false for a hidden or face-down card
            editTurnHistory().addMove(move);
            break;
        }
        default:
            break;
    }
}

void Server_Game::notePlayerEvent(rules::TriggerSpec::Event kind, int playerId, int amount)
{
    if (!automateCardEffects) {
        return;
    }
    TriggerEvent event;
    event.kind = kind;
    event.controllerId = playerId;
    event.eventAmount = amount;
    event.turnPlayerId = activePlayer;
    noteTriggerEvent(event);
}

QList<QPointer<QObject>> Server_Game::enteredCards() const
{
    QList<QPointer<QObject>> cards;
    for (const TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind == rules::TriggerSpec::Event::Entered) {
            cards.append(event.subject);
        }
    }
    return cards;
}

void Server_Game::dropEnteredEvent(const QObject *card)
{
    // The card still enters together with the others, though its own entry goes on in a later command.
    QList<QPair<QPointer<Server_ArrowTarget>, int>> batch;
    QList<Server_Card *> members;
    for (const QPointer<QObject> &entered : enteredCards()) {
        if (auto *each = qobject_cast<Server_Card *>(entered.data())) {
            batch.append({QPointer<Server_ArrowTarget>(each), each->getZoneChanges()});
            members.append(each);
        }
    }
    for (Server_Card *each : members) {
        each->setEnteredWith(batch);
    }
    for (int i = pendingTriggerEvents.size() - 1; i >= 0; --i) {
        if (pendingTriggerEvents[i].kind == rules::TriggerSpec::Event::Entered &&
            pendingTriggerEvents[i].subject == card) {
            pendingTriggerEvents.removeAt(i);
        }
    }
}

/// EntersTappedLine: does a permanent on the battlefield carry an `X enter tapped` line whose selector matches @p card?
/// MTG 614.12: a line covering a general set of permanents doesn't apply to its own card or to cards entering with it,
/// so holders in @p entering are skipped.
static bool entersTappedByLine(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &live,
                               const Server_Card *card,
                               const Server_Player *controller,
                               const QSet<const Server_Card *> &entering)
{
    for (Server_Player *holderPlayer : live) {
        Server_CardZone *holderTable = holderPlayer->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : holderTable ? holderTable->getCards() : QList<Server_Card *>()) {
            if (holder == card || entering.contains(holder)) {
                continue;
            }
            const rules::CardFace *holderFace =
                holder->getFaceDown() || holder->isOfferedTrigger() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r :
                 holderFace ? holderFace->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind != rules::ReplacementSpec::EntersTappedLine) {
                    continue;
                }
                // The line's `OppCtrl` / `YouCtrl` is its holder's controller, not the entering card's.
                if (spec.entersTappedValid.matches(serverrules::factsOf(library, card, controller == holderPlayer,
                                                                        card == holder)) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// F2-6: does a permanent on the battlefield carry an `X enter untapped` line that covers @p card? Read like
/// entersTappedByLine, so the same MTG 614.12 exclusions hold. An untapped line wins over every tapped one: the
/// entering permanent's controller orders the lines (MTG 616.1) and applies "tapped" first. `unreadable` is set when a
/// holder carries an untapped line whose condition or selector can't be judged against @p card.
static bool entersUntappedByLine(const rules::CardScriptLibrary &library,
                                 const QList<Server_Player *> &live,
                                 const Server_Card *card,
                                 const Server_Player *controller,
                                 const QSet<const Server_Card *> &entering,
                                 bool &unreadable)
{
    bool found = false;
    for (Server_Player *holderPlayer : live) {
        Server_CardZone *holderTable = holderPlayer->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *holder : holderTable ? holderTable->getCards() : QList<Server_Card *>()) {
            if (holder == card || entering.contains(holder)) {
                continue;
            }
            const rules::CardFace *holderFace =
                holder->getFaceDown() || holder->isOfferedTrigger() ? nullptr : serverrules::faceOf(library, holder);
            for (const rules::ScriptAbility &r :
                 holderFace ? holderFace->replacements : QList<rules::ScriptAbility>()) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind != rules::ReplacementSpec::EntersUntappedLine) {
                    if (spec.kind == rules::ReplacementSpec::Unsupported &&
                        rules::ReplacementSpec::isEntersUntappedShape(*holderFace, r)) {
                        unreadable = true; // an untapped line the parser can't read (IsPresent$, ValidCause$, ...)
                    }
                    continue;
                }
                const rules::Match m = spec.entersTappedValid.matches(
                    serverrules::factsOf(library, card, controller == holderPlayer, card == holder));
                if (m == rules::Match::Yes) {
                    found = true;
                } else if (m == rules::Match::Unknown) {
                    unreadable = true;
                }
            }
        }
    }
    return found;
}

/// A created token is noted in the turn history before its script and manual types are set (createTokenCard): fills in
/// what @p token really was as it entered.
static void
refreshTokenMove(rules::TurnHistory &history, const rules::CardScriptLibrary &library, const Server_Card *token)
{
    const QPair<quintptr, int> identity{reinterpret_cast<quintptr>(token), token->getZoneChanges()};
    for (int i = history.moves.size() - 1; i >= 0; --i) { // the newest: an address can be used again
        if (history.moves[i].token == identity) {
            rules::CardFacts facts = serverrules::factsOf(library, token, true);
            facts.tokenKnown = true;
            facts.isToken = true;
            history.moves[i].facts = facts;
            return;
        }
    }
}

void Server_Game::applyEnterReplacements(GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = automateCardEffects ? room->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }
    // MTG 614.12: ETB replacements evaluate the battlefield before the move, excluding simultaneously entering cards.
    // enteringWith gives each card's batch.
    QList<QPointer<QObject>> entered; // those whose replacements have not been applied yet in this command
    for (TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind != rules::TriggerSpec::Event::Entered) {
            continue;
        }
        if (!event.enterReplaced) {
            event.enterReplaced = true;
            entered.append(event.subject);
            const auto *token = event.token ? qobject_cast<const Server_Card *>(event.subject.data()) : nullptr;
            if (token && !token->getFaceDown()) {
                refreshTokenMove(editTurnHistory(), *library, token);
            }
        }
    }
    const QList<Server_Player *> live = serverrules::livePlayers(this);

    bool untappedByLine = false; // F2-6: set per entering card below; tapCard then does nothing
    bool untappedManual = false; // F2-6: an untapped line can't be read, so the tap is left to the players
    bool untappedGapDone = false;
    auto recordUntappedGap = [&](const Server_Card *card) {
        if (!untappedGapDone) {
            untappedGapDone = true;
            gaplog::recordGap(this, QStringLiteral("refused:enters-untapped"), card->getName(), {},
                              QStringLiteral("Moved"), QStringLiteral("EntersUntapped"), QStringLiteral("enter"));
        }
    };
    auto tapCard = [&](Server_Player *controller, Server_CardZone *table, Server_Card *card) {
        if (untappedByLine) {
            if (untappedManual) {
                recordUntappedGap(card);
            }
            return;
        }
        const int playerId = controller->getPlayerId();
        mutators::setCardTapped(controller, ges, card, true, false);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::ENTERED_TAPPED);
        notice.set_card_id(card->getId());
        notice.set_card_name(card->getName().toStdString());
        notice.set_zone_name(ZoneNames::TABLE);
        ges.enqueueGameEvent(notice, playerId);
    };

    for (const QPointer<QObject> &enteredCard : entered) {
        auto *card = qobject_cast<Server_Card *>(enteredCard.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }
        const rules::CardFace *face = serverrules::faceOf(*library, card);
        if (!face) {
            continue;
        }
        const QSet<const Server_Card *> enteringSet = enteringWith(this, card);
        card->resetOnEnterBattlefield(); // a new permanent: no loyalty ability used, no activations counted
        // Another permanent's "X enter tapped" line (Kismet, Orb of Dreams, Thalia), read against that permanent's
        // controller.
        // F2-6: an "enters untapped" line beats every "enters tapped" one (the controller orders them, MTG 616.1).
        // One that can't be read leaves the tapping to the players, so nothing is tapped or asked.
        bool untappedUnreadable = false;
        untappedByLine = !card->getTapped() &&
                         entersUntappedByLine(*library, live, card, controller, enteringSet, untappedUnreadable);
        untappedManual = untappedUnreadable && !untappedByLine;
        untappedGapDone = false;
        untappedByLine = untappedByLine || untappedManual; // unreadable: no automatic tap either
        if (!card->getTapped() && entersTappedByLine(*library, live, card, controller, enteringSet)) {
            tapCard(controller, table, card);
        }
        // PW-LOYALTY: a planeswalker enters with counters equal to its printed loyalty (an integer `Loyalty:` line).
        if (!face->loyalty.isEmpty() &&
            face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QStringLiteral("Planeswalker"))) {
            bool loyaltyOk = false;
            const int startLoyalty = face->loyalty.trimmed().toInt(&loyaltyOk);
            if (loyaltyOk && startLoyalty > 0 &&
                card->getCounters().value(card->counterIdForType(QStringLiteral("loyalty")), 0) == 0) {
                // COUNTER-REPLACE: starting loyalty is counters put on it as it enters.
                const int landing = effectsupport::replacedCounterCount(*library, serverrules::livePlayers(this), card,
                                                                        controller, QStringLiteral("loyalty"),
                                                                        startLoyalty, controller, enteringSet);
                mutators::setCardCounterByType(ges, controller->getPlayerId(), table, card, QStringLiteral("loyalty"),
                                               landing);
            }
        }
        if (rules::checkSupport(*face).etbVetoed) {
            continue; // an unsupported static or replacement that may affect ETB keeps the face manual
        }
        applyEtbCounters(this, *library, controller, card, *face, ges, enteringSet); // ETB-COUNTERS
        // EFFECT-REMEMBERED: an Effect that remembered this card grants it extra counters as it enters (the "boon"
        // idiom: `RememberObjects$` plus a `ReplacementEffects$` line putting counters on the remembered card).
        for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(this, *library)) {
            if (!source.remembered.contains(card)) {
                continue;
            }
            for (const rules::ScriptAbility &r : source.lines) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, r);
                if (spec.kind != rules::ReplacementSpec::RememberedEntersWithCounters) {
                    continue;
                }
                rules::CardFacts facts = serverrules::factsOf(*library, card, source.controller == controller, false);
                facts.rememberedKnown = true;
                facts.isRemembered = true;
                if (spec.rememberedCounters.validCard.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                for (const QString &counterType : spec.rememberedCounters.counterTypes) {
                    if (card->getCounters().value(card->counterIdForType(counterType), 0) == 0) {
                        mutators::setCardCounterByType(
                            ges, controller->getPlayerId(), table, card, counterType,
                            effectsupport::replacedCounterCount(*library, live, card, controller, counterType,
                                                                spec.rememberedCounters.counterNum, controller,
                                                                enteringSet));
                    }
                }
            }
        }
        bool tap = false;
        bool noUntap = false;
        int tapUnlessLife = 0;
        const rules::ReplacementSpec::EnterTapped *tapUnlessReveal = nullptr; // SNARL
        for (const rules::ScriptAbility &r : face->replacements) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, r);
            if (spec.kind == rules::ReplacementSpec::SelfDoesntUntap) {
                noUntap = true;
                continue;
            }
            if (spec.kind != rules::ReplacementSpec::SelfEntersTapped) {
                continue;
            }
            const rules::ReplacementSpec::EnterTapped &et = spec.enterTapped;
            switch (et.mode) {
                case rules::ReplacementSpec::EnterTapped::Unconditional:
                    tap = true;
                    // The counters it enters with (vivid and depletion lands); never added twice.
                    if (et.counterCount > 0 &&
                        card->getCounters().value(card->counterIdForType(et.counterType), 0) == 0) {
                        mutators::setCardCounterByType(
                            ges, controller->getPlayerId(), table, card, et.counterType,
                            effectsupport::replacedCounterCount(*library, live, card, controller, et.counterType,
                                                                et.counterCount, controller, enteringSet));
                    }
                    break;
                case rules::ReplacementSpec::EnterTapped::ConditionPresent: {
                    int count = 0;
                    bool unsure = false;
                    for (Server_Player *otherPlayer : live) {
                        Server_CardZone *otherTable = otherPlayer->getZones().value(ZoneNames::TABLE);
                        for (Server_Card *other : otherTable ? otherTable->getCards() : QList<Server_Card *>()) {
                            if (enteringSet.contains(other) || other->isOfferedTrigger()) {
                                continue;
                            }
                            const rules::CardFacts facts =
                                serverrules::factsOf(*library, other, otherPlayer == controller, other == card);
                            const rules::Match m = et.selector.matches(facts);
                            if (m == rules::Match::Unknown) {
                                unsure = true;
                                break;
                            }
                            if (m == rules::Match::Yes) {
                                ++count;
                            }
                        }
                        if (unsure) {
                            break;
                        }
                    }
                    if (!unsure && et.compare.test(count, et.compare.value)) {
                        tap = true;
                    }
                    break;
                }
                case rules::ReplacementSpec::EnterTapped::ConditionOpponents: {
                    int opponents = 0;
                    for (Server_Player *p : live) {
                        if (p != controller) {
                            ++opponents;
                        }
                    }
                    if (et.compare.test(opponents, et.compare.value)) {
                        tap = true;
                    }
                    break;
                }
                case rules::ReplacementSpec::EnterTapped::ConditionLowestLife: {
                    bool allHaveLife = !live.isEmpty();
                    int lowest = 0;
                    bool first = true;
                    for (Server_Player *p : live) {
                        if (!p->hasLifeCounter()) {
                            allHaveLife = false;
                            break;
                        }
                        const int life = p->getLifeTotal();
                        lowest = first ? life : qMin(lowest, life);
                        first = false;
                    }
                    if (allHaveLife && et.compare.test(lowest, et.compare.value)) {
                        tap = true;
                    }
                    break;
                }
                case rules::ReplacementSpec::EnterTapped::UnlessPayLife:
                    if (et.payLife > tapUnlessLife) {
                        tapUnlessLife = et.payLife;
                    }
                    break;
                case rules::ReplacementSpec::EnterTapped::UnlessReveal:
                    if (!tapUnlessReveal) {
                        tapUnlessReveal = &et;
                    }
                    break;
            }
        }
        const int playerId = controller->getPlayerId();
        if (untappedByLine) {
            if (untappedManual && (tap || tapUnlessLife > 0 || tapUnlessReveal)) {
                recordUntappedGap(card);
            }
            // Entering untapped: nothing to tap and no question about paying life or revealing.
            tap = false;
            tapUnlessLife = 0;
            tapUnlessReveal = nullptr;
        }
        if (tap && !card->getTapped()) {
            tapCard(controller, table, card);
        } else if (tapUnlessLife > 0 && !card->getTapped()) {
            if (!controller->hasLifeCounter() || serverrules::payableLife(controller) < tapUnlessLife) {
                tapCard(controller, table, card); // cannot pay the life cost (rule 119.4)
            } else {
                PendingResolve pending;
                pending.promptId = newPromptId();
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessLife = tapUnlessLife;
                pending.spec.kind = PromptSpec::UnlessPay;
                pending.spec.responderId = playerId;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text =
                    QStringLiteral("Pay %1 life so %2 enters untapped?").arg(tapUnlessLife).arg(card->getName());
                pending.spec.options = {{QStringLiteral("pay"), QStringLiteral("Pay %1 life").arg(tapUnlessLife)},
                                        {QStringLiteral("decline"), QStringLiteral("Enter tapped")}};
                deferredEnterPrompts.append(pending);
            }
        }
        if (tapUnlessReveal && tapUnlessLife == 0 && !card->getTapped()) {
            // SNARL: the controller may reveal a matching hand card; with none (or by declining) it enters tapped.
            QList<std::pair<QString, QString>> choices;
            Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
            for (Server_Card *handCard : hand ? hand->getCards() : QList<Server_Card *>()) {
                const rules::CardFacts facts = serverrules::factsOf(*library, handCard, true);
                const rules::Match m = tapUnlessReveal->selector.matches(facts);
                // A card with no script can't be judged and is not offered; one whose types a static may change is.
                if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
                    choices.append({QStringLiteral("reveal:%1").arg(handCard->getId()),
                                    QStringLiteral("Reveal %1").arg(handCard->getName())});
                }
            }
            if (choices.isEmpty()) {
                tapCard(controller, table, card); // nothing to reveal
            } else {
                PendingResolve pending;
                pending.promptId = newPromptId();
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessReveal = true;
                pending.spec.kind = PromptSpec::UnlessPay;
                pending.spec.responderId = playerId;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text =
                    QStringLiteral("Reveal a card from your hand so %1 enters untapped?").arg(card->getName());
                for (const auto &choice : choices) {
                    pending.spec.options.append({choice.first, choice.second});
                }
                pending.spec.options.append({QStringLiteral("decline"), QStringLiteral("Enter tapped")});
                deferredEnterPrompts.append(pending);
            }
        }
        if (noUntap && !card->getDoesntUntap()) {
            controller->setCardAttrHelper(ges, playerId, table->getName(), card->getId(), AttrDoesntUntap,
                                          QStringLiteral("1"));
        }
    }
    if (!entered.isEmpty()) {
        // CR 603.6: enters triggers look at the battlefield with everything that entered on it, so the statics come
        // before the offers, and the facts noted when each card arrived are read again.
        recomputeStatics(ges);
        for (TriggerEvent &event : pendingTriggerEvents) {
            const auto *card = event.kind == rules::TriggerSpec::Event::Entered
                                   ? qobject_cast<const Server_Card *>(event.subject.data())
                                   : nullptr;
            const Server_CardZone *zone = card ? card->getZone() : nullptr;
            if (!zone || zone->getName() != QLatin1String(ZoneNames::TABLE) ||
                card->getZoneChanges() != event.subjectZoneChanges) {
                continue; // gone already: what it was when it arrived stands
            }
            TriggerEvent now = event;
            now.facts = {};
            captureEventCardFacts(now);
            if (now.facts.typesKnown || now.facts.powerKnown || now.facts.cmcKnown) {
                event.facts = now.facts;
            }
        }
    }
    openDeferredEnterPrompt(ges);
}

void Server_Game::openDeferredEnterPrompt(GameEventStorage &ges)
{
    while (!pendingResolve && !deferredEnterPrompts.isEmpty()) {
        PendingResolve pending = deferredEnterPrompts.takeFirst();
        auto *controller = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(pending.cardId) : nullptr;
        // Gone, already tapped, or renamed: there is nothing left to ask.
        if (!card || controller->getConceded() || card->getTapped() || card->getName() != pending.cardName) {
            continue;
        }
        // The life total may have dropped since the card entered (an earlier answer).
        if (pending.enterTapUnlessLife > 0 && serverrules::payableLife(controller) < pending.enterTapUnlessLife) {
            mutators::setCardTapped(controller, ges, card, true, false);
            continue;
        }
        pending.deadline = promptDeadline();
        openPrompt(pending, ges);
    }
}

Response::ResponseCode
Server_Game::answerEnterTapUnlessLife(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges)
{
    auto *controller = qobject_cast<Server_Player *>(getPlayers().value(pending.casterId, nullptr));
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    Server_Card *card = table ? table->getCard(pending.cardId) : nullptr;
    if (!card || !controller || controller->getConceded()) {
        closePrompt(Event_PromptClosed::STALE, QStringLiteral("the card is no longer on the battlefield"), ges);
        return Response::RespContextError;
    }
    closePrompt(Event_PromptClosed::ANSWERED, QString(), ges);
    const int playerId = controller->getPlayerId();
    if (pending.enterTapUnlessReveal) {
        // SNARL: reveal the chosen hand card if it is still there; otherwise (declined or gone) enter tapped.
        Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
        Server_Card *shown = nullptr;
        if (hand && !keys.isEmpty() && keys.first().startsWith(QLatin1String("reveal:"))) {
            bool ok = false;
            const int handId = keys.first().mid(7).toInt(&ok);
            shown = ok ? hand->getCard(handId) : nullptr;
        }
        if (shown) {
            controller->revealCards(hand, {shown}, {shown->getId()}, false, -1, false, ges);
        } else if (!card->getTapped()) {
            mutators::setCardTapped(controller, ges, card, true, false);
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::ENTERED_TAPPED);
            notice.set_card_id(card->getId());
            notice.set_card_name(card->getName().toStdString());
            notice.set_zone_name(ZoneNames::TABLE);
            ges.enqueueGameEvent(notice, playerId);
        }
        openDeferredEnterPrompt(ges);
        return Response::RespOk;
    }
    const bool wantsPay = !keys.isEmpty() && keys.first() == QLatin1String("pay");
    if (wantsPay && controller->hasLifeCounter() &&
        serverrules::payableLife(controller) >= pending.enterTapUnlessLife) {
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = card->getName();
        record.casterPlayerId = playerId;
        ResolveUndoStep lifeStep;
        mutators::changeLife(controller, ges, -pending.enterTapUnlessLife, &lifeStep);
        record.steps.append(lifeStep);
        pushResolveRecord(record);
    } else if (!card->getTapped()) {
        mutators::setCardTapped(controller, ges, card, true, false);
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::ENTERED_TAPPED);
        notice.set_card_id(card->getId());
        notice.set_card_name(card->getName().toStdString());
        notice.set_zone_name(ZoneNames::TABLE);
        ges.enqueueGameEvent(notice, playerId);
    }
    openDeferredEnterPrompt(ges);
    return Response::RespOk;
}

void Server_Game::openCastChoices(GameEventStorage &ges)
{
    const QList<QPair<int, int>> casts = pendingCastChoices;
    pendingCastChoices.clear();
    if (!automateCardEffects) {
        return;
    }
    for (const QPair<int, int> &cast : casts) {
        auto *player = qobject_cast<Server_Player *>(getPlayers().value(cast.first, nullptr));
        Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
        if (Server_Card *spell = stack ? stack->getCard(cast.second) : nullptr) {
            player->openCastChoice(spell, ges);
        }
    }
}

void Server_Game::offerTriggers(GameEventStorage &ges, QList<QPair<int, int>> *created)
{
    const QList<TriggerEvent> events = pendingTriggerEvents;
    pendingTriggerEvents.clear();
    ::offerTriggers(this, events, ges, created);
    departedTriggerBuffs.clear();
}

void Server_Game::noteZoneBatch(const TriggerEvent &batch)
{
    for (TriggerEvent &event : pendingTriggerEvents) {
        if (event.kind == rules::TriggerSpec::Event::ChangesZoneAll && event.originZone == batch.originZone &&
            event.destinationZone == batch.destinationZone) {
            event.batch.append(batch.batch);
            return;
        }
    }
    noteTriggerEvent(batch);
}

void Server_Game::offerZoneBatches(GameEventStorage &ges, QList<QPair<int, int>> *createdOut)
{
    QList<TriggerEvent> events;
    for (const TriggerEvent &event : pendingTriggerEvents) {
        if (offeredByAutomation(event)) {
            events.append(event);
        }
    }
    pendingTriggerEvents.clear();
    ::offerTriggers(this, events, ges, createdOut);
    departedTriggerBuffs.clear();
}

void Server_Game::removeEotBuffs(const QList<EndOfTurnBuff> &buffs)
{
    followBuffTargets(eotBuffs);
    for (const EndOfTurnBuff &buff : buffs) {
        eotBuffs.removeOne(buff);
    }
}

void Server_Game::pruneEotBuffsOf(int playerId, int cardId, quintptr cardKey)
{
    // S5-1: the card is between zones: still the old object, with its old id and zone-change count. Where it ends up
    // (on another player's battlefield it is the same object, CR 400.7) is looked up by followBuffTargets.
    auto *card = reinterpret_cast<Server_Card *>(cardKey);
    const auto moves = [&](int onPlayer, int withId, const QPointer<QObject> &object, int zoneChanges) {
        return zoneChanges >= 0 // it already moved once in this command, so its place is out of date
                   ? card && object == card && zoneChanges == card->getZoneChanges()
                   : onPlayer == playerId && withId == cardId;
    };
    for (int i = eotBuffs.size() - 1; i >= 0; --i) {
        EndOfTurnBuff &buff = eotBuffs[i];
        if (card && buff.mustBlockAttackerCardId != -1 &&
            moves(buff.mustBlockAttackerPlayerId, buff.mustBlockAttackerCardId, buff.mustBlockAttackerCard,
                  buff.mustBlockAttackerZoneChanges)) {
            if (buff.recordedAttackerCardId < 0) {
                buff.recordedAttackerPlayerId = playerId;
                buff.recordedAttackerCardId = cardId;
            }
            buff.mustBlockAttackerCard = card;
            buff.mustBlockAttackerZoneChanges = card->getZoneChanges();
            buff.mustBlockAttackerCardId = EndOfTurnBuff::kOffBattlefield;
        }
        if (!moves(buff.targetPlayerId, buff.targetCardId, buff.targetCard, buff.targetZoneChanges)) {
            continue;
        }
        buff.targetPlayerId = playerId;
        buff.targetCardId = cardId;
        if (card && !buff.addTriggers.isEmpty() && departedTriggerBuffs.size() < 32) {
            departedTriggerBuffs.append({cardKey, buff});
        }
        if (!card && !buff.duration.card) {
            eotBuffs.removeAt(i);
            continue;
        }
        if (!buff.duration.card) {
            if (buff.recordedCardId < 0) {
                buff.recordedPlayerId = playerId;
                buff.recordedCardId = cardId;
            }
            buff.targetCard = card;
            buff.targetZoneChanges = card->getZoneChanges();
        }
        buff.targetCardId = EndOfTurnBuff::kOffBattlefield;
    }
}

bool Server_Game::delayedOfferPending(int effectId) const
{
    for (Server_AbstractPlayer *abstractPlayer : getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(abstractPlayer);
        Server_CardZone *stack = player ? player->getZones().value(ZoneNames::STACK) : nullptr;
        for (const Server_Card *card : stack ? stack->getCards() : QList<Server_Card *>()) {
            if (card->isOfferedTrigger() && rules::isEffectTriggerOffer(card->getOfferedTrigger()) &&
                rules::effectIdOfOffer(card->getOfferedTrigger()) == effectId) {
                return true;
            }
        }
    }
    return false;
}

void Server_Game::pruneEffectStatics()
{
    for (EffectStatic &entry : effectStatics) {
        serverrules::recordObjects(this, entry); // S5-1: at the end of the command that made it
    }
    for (int i = effectStatics.size() - 1; i >= 0; --i) {
        if (effectStatics[i].exileLink || effectStatics[i].exiledWith) {
            // CHANGEZONE-DURATION: kept while the exiled card sits in exile, even once its host (or a token's object)
            // is gone; exilelinks::returnOrphaned acts on it.
            if (effectStatics[i].remembered.isEmpty() ||
                !serverrules::rememberedObjectPresent(this, effectStatics[i].remembered.first())) {
                effectStatics.removeAt(i);
            }
            continue;
        }
        auto *controller = qobject_cast<Server_Player *>(getPlayers().value(effectStatics[i].controllerId, nullptr));
        const bool delayed = effectStatics[i].delayed;
        if (!controller || controller->getConceded() || !serverrules::effectSourceCard(this, effectStatics[i])) {
            effectStatics.removeAt(i);
            continue;
        }
        if (delayed && effectStatics[i].fired && !delayedOfferPending(effectStatics[i].id)) {
            effectStatics.removeAt(i); // fired, and its offer has resolved or been moved away
            continue;
        }
        // FX-S4: a remembered card that has left its zone ends the effect (ExileOnMoved) or is dropped (ForgetOnMoved).
        EffectStatic &entry = effectStatics[i];
        for (int r = entry.remembered.size() - 1; r >= 0; --r) {
            if (serverrules::rememberedObjectPresent(this, entry.remembered[r])) {
                continue;
            }
            if (entry.exileOnMoved) {
                effectStatics.removeAt(i);
                break;
            }
            if (entry.forgetOnMoved) {
                entry.remembered.removeAt(r);
            }
        }
    }
}

void Server_Game::eotDeltaOf(int playerId, int cardId, int &power, int &toughness) const
{
    power = 0;
    toughness = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            power += buff.addPower;
            toughness += buff.addToughness;
        }
    }
}

QStringList Server_Game::eotKeywordsOf(int playerId, int cardId) const
{
    QStringList keywords;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &keyword : buff.addKeywords) {
                if (!keywords.contains(keyword)) {
                    keywords.append(keyword);
                }
            }
        }
    }
    return keywords;
}

int Server_Game::eotPtSwitchesOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId &&
            buff.addKeywords.contains(QString::fromLatin1(rules::kPumpSwitchPT))) {
            ++count;
        }
    }
    return count;
}

bool Server_Game::eotSetPtOf(int playerId, int cardId, int &power, int &toughness, bool *bothSides) const
{
    bool found = false;
    bool sawPower = false;
    bool sawToughness = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            if (buff.setsPower) {
                power = buff.setPower;
                sawPower = true;
            }
            if (buff.setsToughness) {
                toughness = buff.setToughness;
                sawToughness = true;
            }
            found = true;
        }
    }
    if (bothSides) {
        *bothSides = sawPower && sawToughness;
    }
    return found;
}

QStringList Server_Game::eotTypesOf(int playerId, int cardId) const
{
    QStringList types;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            for (const QString &type : buff.addTypes) {
                if (!types.contains(type)) {
                    types.append(type);
                }
            }
        }
    }
    return types;
}

QString Server_Game::eotSummaryOf(int playerId, int cardId) const
{
    int power = 0;
    int toughness = 0;
    eotDeltaOf(playerId, cardId, power, toughness);
    QStringList parts;
    if (power != 0 || toughness != 0) {
        parts.append(QStringLiteral("%1%2/%3%4")
                         .arg(power >= 0 ? QStringLiteral("+") : QString())
                         .arg(power)
                         .arg(toughness >= 0 ? QStringLiteral("+") : QString())
                         .arg(toughness));
    }
    int setPower = 0;
    int setToughness = 0;
    if (eotSetPtOf(playerId, cardId, setPower, setToughness)) {
        bool setsPower = false;
        bool setsToughness = false;
        for (const EndOfTurnBuff &buff : getEotBuffs()) {
            if (buff.setsPT && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
                setsPower = setsPower || buff.setsPower;
                setsToughness = setsToughness || buff.setsToughness;
            }
        }
        if (setsPower && setsToughness) {
            parts.append(QStringLiteral("becomes %1/%2").arg(setPower).arg(setToughness));
        } else if (setsPower) {
            parts.append(QStringLiteral("power becomes %1").arg(setPower));
        } else if (setsToughness) {
            parts.append(QStringLiteral("toughness becomes %1").arg(setToughness));
        }
    }
    const QStringList types = eotTypesOf(playerId, cardId);
    bool removesCardTypes = false;
    bool removesSubTypes = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            removesCardTypes = removesCardTypes || buff.removeCardTypes;
            removesSubTypes =
                removesSubTypes || buff.removeSubTypes || buff.removeCreatureTypes || buff.removeLandTypes;
        }
    }
    if (eotAllCreatureTypesOf(playerId, cardId)) {
        parts.append(QStringLiteral("is every creature type"));
    }
    if (removesCardTypes) {
        parts.append(QStringLiteral("loses its card types"));
    } else if (removesSubTypes) {
        parts.append(QStringLiteral("loses its subtypes"));
    }
    if (!types.isEmpty()) {
        parts.append((removesCardTypes ? QStringLiteral("becomes ") : QStringLiteral("is also ")) +
                     types.join(QLatin1Char(' ')));
    }
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.changesColors && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            const QString names =
                buff.colors.isEmpty() ? QStringLiteral("colorless") : buff.colors.join(QLatin1Char(' '));
            parts.append((buff.overwriteColors ? QStringLiteral("becomes ") : QStringLiteral("is also ")) + names);
        }
    }
    parts.append(eotKeywordsOf(playerId, cardId));
    if (regenShieldsOf(playerId, cardId) > 0) {
        parts.append(QStringLiteral("regeneration shield"));
    }
    if (const int shield = preventShieldOf(playerId, cardId); shield > 0) {
        parts.append(shield >= EndOfTurnBuff::kPreventAll ? QStringLiteral("prevents all damage")
                                                          : QStringLiteral("prevents the next %1 damage").arg(shield));
    }
    return parts.join(QStringLiteral(", "));
}

bool Server_Game::eotApplyTypes(int playerId, int cardId, QStringList &types) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (!buff.removeCardTypes && !buff.removeSubTypes && !buff.removeCreatureTypes && !buff.removeLandTypes &&
            buff.addTypes.isEmpty()) {
            continue;
        }
        rules::applyTypeChange(types, buff.removeCardTypes, buff.removeSubTypes, buff.removeCreatureTypes,
                               buff.addTypes, buff.removeLandTypes);
        changed = true;
    }
    return changed;
}

bool Server_Game::eotAllCreatureTypesOf(int playerId, int cardId) const
{
    // Timestamp order (CR 613.7): a later Animate that removes the creature types (or every subtype or card type)
    // undoes an earlier "is every creature type"; within one buff the removals come first.
    bool all = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.removeCreatureTypes || buff.removeSubTypes || buff.removeCardTypes) {
            all = false;
        }
        if (buff.allCreatureTypes) {
            all = true;
        }
    }
    return all;
}

bool Server_Game::eotApplyColors(int playerId, int cardId, QStringList &colors, bool *overwrote) const
{
    bool changed = false;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (!buff.changesColors || buff.targetPlayerId != playerId || buff.targetCardId != cardId) {
            continue;
        }
        if (buff.overwriteColors) {
            colors = buff.colors;
            if (overwrote) {
                *overwrote = true;
            }
        } else {
            for (const QString &color : buff.colors) {
                if (!colors.contains(color)) {
                    colors.append(color);
                }
            }
        }
        changed = true;
    }
    return changed;
}

int Server_Game::preventShieldOf(int playerId, int cardId) const
{
    qint64 total = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.preventAmount > 0 && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            total += buff.preventAmount;
        }
    }
    return int(qMin<qint64>(total, EndOfTurnBuff::kPreventAll));
}

int Server_Game::regenShieldsOf(int playerId, int cardId) const
{
    int count = 0;
    for (const EndOfTurnBuff &buff : getEotBuffs()) {
        if (buff.regenShield && buff.targetPlayerId == playerId && buff.targetCardId == cardId) {
            ++count;
        }
    }
    return count;
}

void Server_Game::recomputeStatics(GameEventStorage &ges)
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    followBuffTargets(eotBuffs);
    // Drop buffs whose card is no longer on a live player's battlefield (concede, leave).
    for (int i = eotBuffs.size() - 1; i >= 0; --i) {
        if (eotBuffs[i].targetCardId == EndOfTurnBuff::kOffBattlefield) {
            if (!eotBuffs[i].duration.card) {
                eotBuffs.removeAt(i); // on no battlefield (a token that left)
            }
            continue;
        }
        auto *player = qobject_cast<Server_Player *>(getPlayers().value(eotBuffs[i].targetPlayerId, nullptr));
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        // A buff on a player (card id -1, a damage prevention shield) lives while the player does.
        if (!player || player->getConceded() ||
            (eotBuffs[i].targetCardId != -1 && (!table || !table->getCard(eotBuffs[i].targetCardId)))) {
            eotBuffs.removeAt(i);
        }
    }
    effecthandlers::endGainedControlWhileSource(*this, ges);
    // PUMP-DURATIONS: buffs that last only while their source stays (tapped, under the same controller).
    for (int i = eotBuffs.size() - 1; i >= 0; --i) {
        if (eotBuffs[i].duration.tiedToSource() && !buffSourceHolds(eotBuffs[i])) {
            eotBuffs.removeAt(i);
        }
    }
    pruneEffectStatics();
    if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
        serverrules::checkPermanentAscend(this, *library, ges);
        recomputePtStatics(this, *library, ges, &sbaState.ptUncertain);
        syncHasteStatics(this, *library, ges);
    }
}

bool Server_Game::buffSourceHolds(const EndOfTurnBuff &buff) const
{
    for (Server_AbstractParticipant *participant : getPlayers().values()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        for (const Server_Card *source : table ? table->getCards() : QList<Server_Card *>()) {
            if (reinterpret_cast<quintptr>(source) == buff.duration.sourceKey) {
                return source->getZoneChanges() == buff.duration.sourceZoneChanges &&
                       (buff.duration.sourceController < 0 || player->getPlayerId() == buff.duration.sourceController) &&
                       (!buff.duration.sourceTapped || source->getTapped());
            }
        }
    }
    return false;
}

EndStepDuty::What EndStepDuty::what() const
{
    using EndStep = rules::TokenEffect::EndStep;
    switch (static_cast<EndStep>(action)) {
        case EndStep::Exile:
        case EndStep::ExileCombat:
        case EndStep::YourExile:
            return What::Exile;
        case EndStep::Destroy:
            return What::Destroy;
        default:
            return What::Sacrifice;
    }
}

EndStepDuty::When EndStepDuty::when() const
{
    using EndStep = rules::TokenEffect::EndStep;
    switch (static_cast<EndStep>(action)) {
        case EndStep::ExileCombat:
        case EndStep::SacrificeCombat:
            return When::EndOfCombat;
        case EndStep::YourSacrifice:
        case EndStep::YourExile:
            return When::YourEndStep;
        case EndStep::YourSacrificeUpkeep:
            return When::YourUpkeep;
        default:
            return When::EndStep;
    }
}

void Server_Game::addEndStepDuty(EndStepDuty duty)
{
    duty.madeInEndStep = duty.madeInEndStep || activePhase >= END_PHASE;
    if (duty.creatorId < 0) {
        duty.creatorId = duty.playerId;
    }
    duty.zoneChanges = duty.card ? duty.card->getZoneChanges() : 0;
    duty.object = const_cast<Server_Card *>(duty.card);
    endStepDuties.append(duty);
}

void Server_Game::reinstateEndStepDuty(const EndStepDuty &duty)
{
    endStepDuties.append(duty);
}

void Server_Game::removeEndStepDuty(int playerId, int cardId)
{
    for (int i = endStepDuties.size() - 1; i >= 0; --i) {
        if (endStepDuties[i].playerId == playerId && endStepDuties[i].cardId == cardId) {
            endStepDuties.removeAt(i);
        }
    }
}

QList<EndStepDuty> Server_Game::takeDueEndStepDuties(DutyMoment moment)
{
    QList<EndStepDuty> due;
    const auto present = [this](int playerId) {
        const auto *player = qobject_cast<const Server_Player *>(getPlayers().value(playerId, nullptr));
        return player && !player->getConceded();
    };
    for (int i = 0; i < endStepDuties.size();) {
        const EndStepDuty &duty = endStepDuties[i];
        if (!present(duty.creatorId)) {
            endStepDuties.removeAt(i); // CR 800.4a: the delayed trigger of a player who left is gone
            continue;
        }
        bool isDue = false;
        switch (duty.when()) {
            case EndStepDuty::When::EndStep:
                isDue = !duty.madeInEndStep && (moment == DutyMoment::EndStep || moment == DutyMoment::TurnEnded);
                break;
            case EndStepDuty::When::YourEndStep:
                // The turn-ended hooks run after activePlayer already names the next turn's player.
                isDue = !duty.madeInEndStep &&
                        ((moment == DutyMoment::EndStep && duty.creatorId == activePlayer) ||
                         (moment == DutyMoment::TurnEnded && duty.creatorId == turnChange.outgoingPlayer));
                break;
            case EndStepDuty::When::EndOfCombat:
                isDue = moment == DutyMoment::EndOfCombat; // CR 511: not held back by an end step it was made in
                break;
            case EndStepDuty::When::YourUpkeep:
                isDue = moment == DutyMoment::Upkeep && duty.creatorId == activePlayer;
                break;
        }
        if (isDue) {
            due.append(endStepDuties.takeAt(i));
        } else {
            ++i;
        }
    }
    return due;
}

Server_Card *Server_Game::endStepDutyCard(const EndStepDuty &duty, Server_Player **controller) const
{
    if (duty.object.isNull()) {
        return nullptr;
    }
    for (Server_AbstractParticipant *participant : getParticipants().values()) {
        auto *player = qobject_cast<Server_Player *>(participant);
        Server_CardZone *table =
            player && !player->getConceded() ? player->getZones().value(ZoneNames::TABLE) : nullptr;
        for (Server_Card *candidate : table ? table->getCards() : QList<Server_Card *>()) {
            if (static_cast<const QObject *>(candidate) == duty.object.data()) {
                if (candidate->getZoneChanges() != duty.zoneChanges) {
                    return nullptr; // CR 400.7: it left and came back, a new object
                }
                if (controller) {
                    *controller = player;
                }
                return candidate;
            }
        }
    }
    return nullptr;
}

void Server_Game::applyAdvisorySbas(GameEventStorage &ges, bool afterUndo)
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
        runAdvisorySbas(this, *library, ges, afterUndo);
    }
    if (afterUndo) {
        stateTriggerResolvesSeen = resolvesRecorded; // an undo never offers
    } else {
        offerStateTriggers(ges);
    }
}

void Server_Game::offerStateTriggers(GameEventStorage &ges)
{
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library || pendingResolve) {
        return; // no priority while a resolve waits for an answer
    }
    // Building the watcher list is not free: only do it when something on a battlefield, or an effect or a buff,
    // could carry a Mode$ Always line.
    bool possible = !serverrules::effectTriggerSources(this, *library).isEmpty();
    for (const EndOfTurnBuff &buff : eotBuffs) {
        possible = possible || !buff.addTriggers.isEmpty();
    }
    for (Server_AbstractPlayer *player : getPlayers()) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (int c = 0; table && !possible && c < table->getCards().size(); ++c) {
            const auto lookup = library->find(table->getCards()[c]->getName());
            for (int f = 0; lookup && !possible && f < lookup.script->faces.size(); ++f) {
                const rules::CardFace &face = lookup.script->faces[f];
                for (const rules::ScriptAbility &trigger : face.triggers) {
                    possible = possible || trigger.api == QLatin1String("Always");
                }
                for (const QString &svar : face.svars) {
                    possible = possible || svar.startsWith(QLatin1String("Mode$ Always "));
                }
            }
        }
    }
    QList<QPair<int, int>> created;
    if (possible) {
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::State;
        event.turnPlayerId = activePlayer;
        event.controllerId = activePlayer;
        ::offerTriggers(this, {event}, ges, &created);
    }
    // Offers the last resolve brought about are withdrawn with it if it is undone.
    if (!created.isEmpty() && resolvesRecorded > stateTriggerResolvesSeen) {
        addOffersToLastResolve(created);
    }
    stateTriggerResolvesSeen = resolvesRecorded;
}

void Server_Game::removeParticipant(Server_AbstractParticipant *participant, Event_Leave::LeaveReason reason)
{
    pendingTriggerEvents.clear();
    room->getServer()->removePersistentPlayer(QString::fromStdString(participant->getUserInfo()->name()), room->getId(),
                                              gameId, participant->getPlayerId());
    participants.remove(participant->getPlayerId());
    if (!participant->isSpectator()) {
        // CR 800.4m: the seat stays in turn order for effects that wait for that player's turn.
        for (int id : seatOrder) {
            if (!seatHistory.contains(id)) {
                seatHistory.append(id);
            }
        }
        // Seats that were never ordered take turns by id (see nextTurn).
        QList<int> unordered = getPlayers().keys();
        unordered.append(participant->getPlayerId());
        std::sort(unordered.begin(), unordered.end());
        for (int id : unordered) {
            if (!seatHistory.contains(id)) {
                seatHistory.append(id);
            }
        }
    }
    seatOrder.removeAll(participant->getPlayerId());
    extraTurnQueue.removeAll(participant->getPlayerId());
    turnsToSkip.remove(participant->getPlayerId());
    phaseSkips.removeIf(
        [id = participant->getPlayerId()](const PhaseSkipEntry &entry) { return entry.playerId == id; });

    bool spectator = participant->isSpectator();
    GameEventStorage ges;
    cancelPromptFor(participant->getPlayerId(), ges);
    if (!spectator) {
        auto *player = static_cast<Server_AbstractPlayer *>(participant);
        removeArrowsRelatedToPlayer(ges, player);
        unattachCards(ges, player);
        passDesignationsFrom(participant->getPlayerId(), ges);
        // Their statics stop applying now that they are out of `participants`.
        recomputeStatics(ges);
    }

    Event_Leave event;
    event.set_reason(reason);
    ges.enqueueGameEvent(event, participant->getPlayerId());
    ges.sendToGame(this);

    bool playerActive = activePlayer == participant->getPlayerId();
    bool playerHost = hostId == participant->getPlayerId();
    participant->prepareDestroy();
    flushRulesState();

    if (playerHost) {
        // Pass host to the next player in seat order so the game always keeps
        // a host while players remain.
        int newHostId = -1;
        for (int id : seatOrder) {
            if (participants.contains(id)) {
                newHostId = id;
                break;
            }
        }
        if (newHostId == -1) {
            for (auto *otherPlayer : getPlayers().values()) {
                newHostId = otherPlayer->getPlayerId();
                break;
            }
        }
        if (newHostId != -1) {
            hostId = newHostId;
            sendGameEventContainer(prepareGameEvent(Event_GameHostChanged(), hostId));
        } else {
            gameClosed = true;
            deleteLater();
            return;
        }
    }
    if (!spectator) {
        stopGameIfFinished();
        if (gameStarted && playerActive) {
            nextTurn();
        }
    }

    ServerInfo_Game gameInfo;
    getInfo(gameInfo);
    emit gameInfoChanged(gameInfo);
}

void Server_Game::removeArrowsRelatedToPlayer(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);

    combat::playerLeft(this, ges, player->getPlayerId());

    // Remove all arrows of other players pointing to the player being removed or to one of his cards.
    // Also remove all arrows starting at one of his cards. This is necessary since players can create
    // arrows that start at another person's cards.
    for (Server_AbstractPlayer *anyPlayer : getPlayers().values()) {
        QList<Server_Arrow *> toDelete;
        for (auto *arrow : anyPlayer->getArrows().values()) {
            auto *targetCard = qobject_cast<Server_Card *>(arrow->getTargetItem());
            if (targetCard) {
                if (targetCard->getZone() != nullptr && targetCard->getZone()->getPlayer() == player) {
                    toDelete.append(arrow);
                }
            } else if (arrow->getTargetItem() == player) {
                toDelete.append(arrow);
            }

            // Don't use else here! It has to happen regardless of whether targetCard == 0.
            if (arrow->getStartCard()->getZone() != nullptr &&
                arrow->getStartCard()->getZone()->getPlayer() == player) {
                toDelete.append(arrow);
            }
        }
        for (auto *arrow : toDelete) {
            Event_DeleteArrow event;
            event.set_arrow_id(arrow->getId());
            ges.enqueueGameEvent(event, anyPlayer->getPlayerId());

            anyPlayer->deleteArrow(arrow->getId());
        }
    }
}

void Server_Game::unattachCards(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);

    for (auto zone : player->getZones()) {
        for (auto card : zone->getCards()) {
            // Make a copy of the list because the original one gets modified during the loop
            QList<Server_Card *> attachedCards = card->getAttachedCards();
            for (Server_Card *attachedCard : attachedCards) {
                auto otherPlayer = attachedCard->getZone()->getPlayer();
                // do not modify the current player's zone!
                // this would cause the current card iterator to be invalidated!
                // we only have to return cards owned by other players
                // because the current player is leaving the game anyway
                if (otherPlayer != player) {
                    otherPlayer->unattachCard(ges, attachedCard);
                }
            }
        }
    }
}

bool Server_Game::kickParticipant(int playerId)
{
    QMutexLocker locker(&gameMutex);

    auto *participant = participants.value(playerId);
    if (!participant) {
        return false;
    }

    GameEventContainer *gec = prepareGameEvent(Event_Kicked(), -1);
    participant->sendGameEvent(*gec);
    delete gec;

    removeParticipant(participant, Event_Leave::USER_KICKED);

    return true;
}

void Server_Game::registerTurnHooks()
{
    // Order matters: phase triggers are offered before phase stops are announced, as before the hook list existed.
    // D4: an end step that never came (the turn went straight on) still does what it was due to do, once. Before
    // the sweep lets what was made during the end step wait for the next one.
    turnHooks.addTurnEnded([](Server_Game &game) { game.runDuties(DutyMoment::TurnEnded); });
    // D5: what lasted until the end of the turn that is over, then what lasted until the turn that begins.
    turnHooks.addTurnEnded([](Server_Game &game) {
        GameEventStorage ges;
        game.sweepDurations(
            {serverrules::DurationMoment::TurnEnd, game.turnChange.outgoingPlayer, game.turnChange.outgoingTurn}, ges);
        game.sweepDurations({serverrules::DurationMoment::TurnStart, game.activePlayer}, ges);
    });
    turnHooks.addPhaseBegan([](Server_Game &game, int fromPhase, int toPhase) {
        game.offerPhaseTriggers(fromPhase, toPhase, game.activePlayer);
    });
    turnHooks.addPhaseBegan(
        [](Server_Game &game, int fromPhase, int toPhase) { game.notifyPhaseStops(fromPhase, toPhase); });
}

void Server_Game::runDuties(DutyMoment moment)
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    // An unearthed permanent that left and was put back by an undo is the same object: its exile is still to come.
    for (int i = departedUnearths.size() - 1; i >= 0; --i) {
        if (endStepDutyCard(departedUnearths[i])) {
            endStepDuties.append(departedUnearths.takeAt(i));
        } else if (departedUnearths[i].object.isNull()) {
            departedUnearths.removeAt(i);
        }
    }
    if (endStepDuties.isEmpty()) {
        return;
    }
    // ALT-S2: the exile of an unearthed permanent is announced as such. Who was waiting for one is noted first, because
    // the card has a new id, and perhaps another player's zone, once it is exiled.
    struct Unearthed
    {
        QPointer<Server_Card> card;
        int controllerId;
        int cardId;
        QString name;
    };
    QList<Unearthed> unearthed;
    for (const EndStepDuty &duty : endStepDuties) {
        Server_Player *controller = nullptr;
        Server_Card *card = duty.source == QLatin1String(UNEARTH_DUTY) ? endStepDutyCard(duty, &controller) : nullptr;
        if (card) {
            unearthed.append(
                {card, controller->getPlayerId(), card->getId(), card->getFaceDown() ? QString() : card->getName()});
        }
    }
    GameEventStorage ges;
    runEndStepDuties(this, ges, moment);
    for (const Unearthed &entry : unearthed) {
        const Server_CardZone *zone = entry.card ? entry.card->getZone() : nullptr;
        if (!zone || zone->getName() != QLatin1String(ZoneNames::EXILE)) {
            continue; // not due yet, or left to the player
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::ALT_CAST_EXILED);
        notice.set_card_id(entry.cardId);
        notice.set_card_name(entry.name.toStdString());
        notice.set_zone_name(ZoneNames::EXILE);
        notice.set_reason(UNEARTH_DUTY);
        ges.enqueueGameEvent(notice, entry.controllerId);
    }
    ges.sendToGame(this);
}

void Server_Game::sweepDurations(const serverrules::DurationMoment &moment, GameEventStorage &ges)
{
    using serverrules::DurationMoment;
    const auto lapsesAt = [](const serverrules::Duration &duration, const QList<DurationMoment> &moments) {
        return std::any_of(moments.begin(), moments.end(),
                           [&duration](const DurationMoment &when) { return serverrules::expiredAt(duration, when); });
    };
    // ANIM-S2: a permanent animation stays until its permanent leaves the battlefield.
    const auto dropBuffs = [&](const QList<DurationMoment> &moments) {
        followBuffTargets(eotBuffs); // what left is not counted as ending now
        const int before = int(eotBuffs.size());
        eotBuffs.erase(std::remove_if(eotBuffs.begin(), eotBuffs.end(),
                                      [&](const EndOfTurnBuff &buff) { return lapsesAt(buff.duration, moments); }),
                       eotBuffs.end());
        return before - int(eotBuffs.size());
    };
    // One notice for everything that ended together, then the board without it. Sent before the next group ends.
    const auto announce = [&](Event_GameLogNotice::NoticeType type, int count) {
        if (count == 0) {
            return;
        }
        Event_GameLogNotice notice;
        notice.set_notice_type(type);
        notice.set_value(count);
        ges.enqueueGameEvent(notice, -1);
        recomputeStatics(ges);
        applyAdvisorySbas(ges);
        ges.flushToGame(this);
    };

    switch (moment.kind) {
        case DurationMoment::TurnEnd: {
            const QList<DurationMoment> ends = turnEndMoments();
            const int buffsEnded = dropBuffs(ends);
            if (automateCardEffects) {
                announce(Event_GameLogNotice::EOT_BUFFS_CLEARED, buffsEnded);
            }
            for (EndStepDuty &duty : endStepDuties) {
                duty.madeInEndStep = false; // the end step it was made in is over; the next one is its
            }
            int staticsEnded = 0;
            for (int i = effectStatics.size() - 1; i >= 0; --i) {
                EffectStatic &entry = effectStatics[i];
                const bool lapses = lapsesAt(entry.duration, ends);
                if (entry.delayed) {
                    // DELAY-S1: a delayed trigger outlives the turn unless it was for this turn only or has fired and
                    // been dealt with.
                    if ((entry.fired && !delayedOfferPending(entry.id)) || (lapses && entry.armed)) {
                        effectStatics.removeAt(i);
                    } else {
                        entry.armed = true;
                    }
                } else if (lapses) { // emblems and until-next-turn effects stay
                    effectStatics.removeAt(i);
                    ++staticsEnded;
                }
            }
            if (automateCardEffects && gameStarted) {
                announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, staticsEnded);
            }
            break;
        }
        case DurationMoment::TurnStart: {
            // DURATIONS: `UntilYourNextTurn` ends at its controller's next untap. CR 800.4m: so does what a player who
            // has left made, when the turn of their seat would have begun.
            const QList<DurationMoment> starts = turnStartMoments();
            int ended = 0;
            for (int i = effectStatics.size() - 1; i >= 0; --i) {
                if (lapsesAt(effectStatics[i].duration, starts)) {
                    effectStatics.removeAt(i);
                    ++ended;
                }
            }
            ended += dropBuffs(starts);
            if (automateCardEffects && gameStarted) {
                announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, ended);
            }
            // Last of the whole change of turn: permanents taken for the turn that ended go back.
            effecthandlers::returnGainedControl(*this);
            break;
        }
        case DurationMoment::EndOfCombat: {
            QList<int> ids;
            for (const EffectStatic &entry : effectStatics) {
                if (lapsesAt(entry.duration, {moment})) {
                    ids.append(entry.id);
                }
            }
            QList<EndOfTurnBuff> buffs; // PUMP-DURATIONS
            for (const EndOfTurnBuff &buff : eotBuffs) {
                if (lapsesAt(buff.duration, {moment})) {
                    buffs.append(buff);
                }
            }
            if (ids.isEmpty() && buffs.isEmpty()) {
                return;
            }
            if (CombatAdvance *advance = activeCombatAdvance()) {
                combatadvance::noteExpired(this, *advance, ids, buffs); // COMBAT-UNDO: the hop can be taken back
            }
            for (int id : ids) {
                removeEffectStaticById(id);
            }
            removeEotBuffs(buffs);
            announce(Event_GameLogNotice::EFFECT_STATICS_ENDED, int(ids.size() + buffs.size()));
            break;
        }
    }
}

void Server_Game::setActivePlayer(int _activePlayer)
{
    QMutexLocker locker(&gameMutex);

    removeArrows(0, true);

    releaseUntapHolds();
    // The turn-ended hooks below see the player and turn that are ending through turnChange: by then activePlayer
    // and turnNumber already name the next turn.
    turnChange.outgoingPlayer = activePlayer;
    turnChange.outgoingTurn = turnNumber;
    turnChange.skippedSeats = pendingSkippedSeats;
    pendingSkippedSeats.clear();
    activePlayer = _activePlayer;
    ++turnNumber;
    if (!startingExtraTurn) {
        lastRegularTurnPlayer = _activePlayer;
    }
    // Rule 302.6: what the new active player controls now has been under their control since their turn began.
    if (Server_AbstractPlayer *active = getPlayers().value(activePlayer, nullptr)) {
        if (Server_CardZone *table = active->getZones().value(ZoneNames::TABLE)) {
            GameEventStorage sickGes;
            for (Server_Card *c : table->getCards()) {
                if (c->getSummoningSick()) {
                    active->setCardAttrHelper(sickGes, activePlayer, ZoneNames::TABLE, c->getId(), AttrSummoningSick,
                                              QStringLiteral("0"));
                }
            }
            sickGes.sendToGame(this);
        }
    }
    endStepHandled = false;
    offeredPhasesThisTurn = 0;
    stopsNotifiedThisTurn = 0;
    if (!extraPhaseQueue.isEmpty()) {
        extraPhaseQueue.clear(); // EXTRA-PHASES: an AddPhase insertion only applies within the turn that queued it
        extraPhasesDirty = true;
    }
    turnOverPhaseSkips();
    spellsCastThisTurn.clear();
    lastTurnHistory = turnHistory;
    turnHistory = std::make_shared<rules::TurnHistory>();
    turnHistory->lifeLostLastTurn = lastTurnHistory->lifeLost;
    turnHistory->drawnLastTurn = lastTurnHistory->drawn;
    historyAtCommandStart = turnHistory;
    ++turnHistoryEpoch;
    dropCombatAdvances(); // COMBAT-UNDO: a snapshot of an earlier turn is of no use

    // Damage wears off at the end of every turn; with card effects automated the server clears it here.
    if (automateCardEffects) {
        GameEventStorage damageGes;
        for (Server_AbstractPlayer *p : getPlayers()) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *c : table ? table->getCards() : QList<Server_Card *>()) {
                if (c->getDamage() > 0) {
                    mutators::setCardDamage(p, damageGes, c->getId(), 0);
                }
            }
        }
        damageGes.sendToGame(this);
    }

    turnHooks.runTurnEnded(*this);

    Event_SetActivePlayer event;
    event.set_active_player_id(activePlayer);
    event.set_turn_number(turnNumber);
    sendGameEventContainer(prepareGameEvent(event, -1));

    if (!pendingDesignations.isEmpty()) {
        GameEventStorage ges;
        for (int designation : pendingDesignations.values()) {
            setDesignationHolder(designation, activePlayer, ges);
        }
        ges.sendToGame(this);
    }

    phaseInActivePlayer();
    holdUntapRestricted();
    setActivePhase(0);
    untapForOtherPlayerStatics();
}

void Server_Game::phaseInActivePlayer()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    // PHASING: the active player's phased-out permanents phase in before they untap (CR 502.1).
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr));
    if (!player || player->getConceded()) {
        return;
    }
    GameEventStorage ges;
    phasing::phaseInForPlayer(this, player, ges);
    ges.sendToGame(this);
}

void Server_Game::holdUntapRestricted()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    GameEventStorage ges;
    // OPT-ATTACK-COST: an exerted permanent skips its controller's next untap step; the mark is spent here.
    if (auto *active = qobject_cast<Server_Player *>(getPlayers().value(activePlayer, nullptr))) {
        Server_CardZone *activeTable = active->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
            if (!card->getExerted()) {
                continue;
            }
            card->setExerted(false);
            if (!card->getDoesntUntap()) {
                active->setCardAttrHelper(ges, activePlayer, ZoneNames::TABLE, card->getId(), AttrDoesntUntap,
                                          QStringLiteral("1"));
                untapHolds.append({activePlayer, card->getId()});
            }
        }
    }
    for (const auto &[ownerId, cardId] : effectsupport::untapRestrictedCards(this, *library, activePlayer)) {
        Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(cardId) : nullptr;
        if (!card || card->getDoesntUntap()) {
            continue;
        }
        owner->setCardAttrHelper(ges, ownerId, ZoneNames::TABLE, cardId, AttrDoesntUntap, QStringLiteral("1"));
        untapHolds.append({ownerId, cardId});
    }
    ges.sendToGame(this);
}

void Server_Game::releaseUntapHolds()
{
    if (untapHolds.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    for (const auto &[ownerId, cardId] : untapHolds) {
        Server_AbstractPlayer *owner = getPlayers().value(ownerId, nullptr);
        Server_CardZone *table = owner ? owner->getZones().value(ZoneNames::TABLE) : nullptr;
        Server_Card *card = table ? table->getCard(cardId) : nullptr;
        if (card && card->getDoesntUntap()) {
            owner->setCardAttrHelper(ges, ownerId, ZoneNames::TABLE, cardId, AttrDoesntUntap, QStringLiteral("0"));
        }
    }
    untapHolds.clear();
    ges.sendToGame(this);
}

void Server_Game::untapForOtherPlayerStatics()
{
    if (!automateCardEffects || !gameStarted) {
        return;
    }
    const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
    if (!library) {
        return;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(this);
    // Collect first, then untap: an untap can raise triggers that change the board.
    QList<std::pair<Server_Player *, Server_Card *>> toUntap;
    for (Server_Player *source : players) {
        if (source->getPlayerId() == activePlayer) {
            continue; // "each other player's untap step": not the source controller's own
        }
        const Server_CardZone *sourceTable = source->getZones().value(ZoneNames::TABLE);
        if (!sourceTable) {
            continue;
        }
        for (const Server_Card *holder : sourceTable->getCards()) {
            if (holder->getFaceDown() || holder->isOfferedTrigger() || !serverrules::exists(holder)) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(*library, holder);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                const rules::UntapOtherStatic spec = rules::UntapOtherStatic::parse(ability);
                if (!spec.isSupported()) {
                    continue;
                }
                for (Server_Player *owner : players) {
                    const Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE);
                    if (!table) {
                        continue;
                    }
                    for (Server_Card *card : table->getCards()) {
                        if (!card->getTapped() || card->getFaceDown() || card->isOfferedTrigger() ||
                            !serverrules::exists(card)) {
                            continue;
                        }
                        const rules::CardFacts facts =
                            serverrules::factsOf(*library, card, owner == source, card == holder, false, holder);
                        if (spec.valid.matches(facts) != rules::Match::Yes) {
                            continue;
                        }
                        const std::pair<Server_Player *, Server_Card *> entry{owner, card};
                        if (!toUntap.contains(entry)) {
                            toUntap.append(entry);
                        }
                    }
                }
            }
        }
    }
    if (toUntap.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    for (const auto &[owner, card] : toUntap) {
        if (!card->getTapped()) {
            continue;
        }
        owner->setCardAttrHelper(ges, owner->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrTapped,
                                 QStringLiteral("0"));
        noteCardEvent(rules::TriggerSpec::Event::Untaps, card);
    }
    ges.sendToGame(this);
}

void Server_Game::beginCombatAdvance()
{
    if (!combatAdvance) {
        combatAdvance = combatadvance::begin(this);
    }
}

void Server_Game::finishCombatAdvance()
{
    if (const auto advance = std::exchange(combatAdvance, {})) {
        combatadvance::finish(this, *advance);
    }
}

void Server_Game::rewindStep(int phase, int offeredPhases, int stopsNotified, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    activePhase = phase;
    offeredPhasesThisTurn = offeredPhases;
    stopsNotifiedThisTurn = stopsNotified;
    heldHopPhase = -1; // nothing advances again by itself after an undo
    Event_SetActivePhase event;
    event.set_phase(activePhase);
    ges.enqueueGameEvent(event, -1);
}

QString Server_Game::stepBookkeepingDigest() const
{
    QStringList parts;
    parts << QString::number(extraPhaseQueue.size()) << QString::number(extraPhasesDirty)
          << QString::number(pendingTriggerEvents.size()) << QString::number(pendingResolve.has_value())
          << QString::number(resolvesRecorded) << QString::number(monarchId) << QString::number(initiativeId)
          << QString::number(endStepHandled);
    for (const PhaseSkipEntry &skip : phaseSkips) {
        parts << QStringLiteral("s%1:%2:%3").arg(skip.id).arg(skip.live).arg(skip.used);
    }
    for (const StackRef &ref : stackOrder) {
        parts << QStringLiteral("t%1.%2").arg(ref.playerId).arg(ref.cardId);
    }
    return parts.join(QLatin1Char('|'));
}

void Server_Game::setActivePhase(int newPhase)
{
    QMutexLocker locker(&gameMutex);

    newPhase = redirectPhase(newPhase);

    removeArrows(newPhase);
    // CR 511: what is due at the end of combat is done at the beginning of that step. A jump out of combat past the
    // step still has it happen, and before combat::reset forgets the combat so the triggers see it.
    if (activePhase >= combat::FIRST_PHASE && activePhase < combat::LAST_PHASE &&
        (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) {
        runDuties(DutyMoment::EndOfCombat);
    }
    if (combatState.isActive() && (newPhase < combat::FIRST_PHASE || newPhase > combat::LAST_PHASE)) {
        // Combat lives from declare attackers to end of combat; leaving that window forgets it.
        GameEventStorage ges;
        combat::reset(this, ges);
        ges.sendToGame(this);
    }
    serverrules::expireEndOfCombatEffects(this, activePhase, newPhase);
    const int previousPhase = activePhase;
    activePhase = newPhase;
    if (previousPhase == 0 && newPhase != 0) {
        releaseUntapHolds(); // REPL-UNTAP: the untap step is over
    }

    Event_SetActivePhase event;
    event.set_phase(activePhase);
    sendGameEventContainer(prepareGameEvent(event, -1));
    if (extraPhasesDirty) {
        flushRulesState();
    }

    // A static delayed trigger of the extra phase that just began applies before anything triggers off the step.
    if (const auto onStart = std::exchange(startingExtraPhase, {}); onStart && automateCardEffects && gameStarted) {
        onStart();
    }
    if (commanderRules && gameStarted && activePhase == END_PHASE && !endStepHandled) {
        runEndStepHooks();
    }
    if (activePhase == combat::LAST_PHASE && previousPhase != combat::LAST_PHASE) {
        runDuties(DutyMoment::EndOfCombat); // the beginning of the end of combat step; its effects end with the phase
    }
    if (activePhase == UPKEEP_PHASE && previousPhase != UPKEEP_PHASE) {
        runDuties(DutyMoment::Upkeep);
    }
    if (activePhase == END_PHASE) {
        runDuties(DutyMoment::EndStep);
    }
    turnHooks.runPhaseBegan(*this, previousPhase, newPhase);
}

void Server_Game::autoPassSteps(GameEventStorage &ges, bool handDraw, bool combatConfirmed)
{
    QMutexLocker locker(&gameMutex);

    if (!automateCardEffects || !gameStarted || activePlayer == -1) {
        return;
    }
    const auto hasStop = [this](int phase) {
        for (auto it = phaseStops.constBegin(); it != phaseStops.constEnd(); ++it) {
            if ((it.value() & (1u << phase)) && participants.contains(it.key())) {
                return true;
            }
        }
        return false;
    };
    // The command's own events (the draw, the confirm, the damage) go out before the step changes.
    const auto advance = [this, &ges](int phase) {
        ges.flushToGame(this);
        beginCombatAdvance(); // COMBAT-UNDO: remember what the hops change
        setActivePhase(phase);
    };
    struct AdvanceEnd
    {
        Server_Game *game;
        ~AdvanceEnd()
        {
            game->finishCombatAdvance();
        }
    } advanceEnd{this};
    // Remembers the step a hop waits in, so clearing what waits by any command (moving a trigger off the stack
    // included) finishes the hop later.
    const auto hold = [this]() {
        heldHopPhase = activePhase;
        heldHopEpoch = turnHistoryEpoch;
    };
    heldHopPhase = -1;
    constexpr int drawPhase = 2;
    constexpr int main1Phase = 3;
    constexpr int combatDamagePhase = combat::DECLARE_BLOCKERS_PHASE + 1;
    constexpr int endOfCombatPhase = combat::LAST_PHASE;
    constexpr int main2Phase = 9;
    const CombatState &state = combatState;

    // Unconfirming reopens the earlier step, so what the command was waiting for works again.
    if (combatConfirmed) {
        if (activePhase == combat::DECLARE_BLOCKERS_PHASE && !state.getAttackersConfirmed()) {
            advance(combat::DECLARE_ATTACKERS_PHASE);
            return;
        }
        if (activePhase == combatDamagePhase && state.getAttackersConfirmed() && !state.getBlockersConfirmed() &&
            state.getDamageStep() == 0) {
            advance(combat::DECLARE_BLOCKERS_PHASE);
            return;
        }
    }

    if (stepsWaitOnPlayer()) {
        hold();
        return;
    }
    // Each hop is re-checked after the phase hooks ran: a phase trigger offered by the step just entered holds the
    // next hop back.
    if (handDraw && activePhase == drawPhase && !hasStop(drawPhase)) {
        advance(main1Phase);
        return;
    }
    if (!state.isActive()) {
        return;
    }
    if (activePhase == combat::DECLARE_ATTACKERS_PHASE && state.getAttackersConfirmed() &&
        !state.getAttacks().isEmpty() && !state.getBlockersConfirmed() && state.getBlockConfirmedBy().isEmpty() &&
        state.getDamageStep() == 0) {
        advance(combat::DECLARE_BLOCKERS_PHASE);
        return;
    }
    if (activePhase == combat::DECLARE_BLOCKERS_PHASE && state.getAttackersConfirmed() &&
        state.getBlockersConfirmed() && state.getDamageStep() == 0) {
        advance(combatDamagePhase);
        return;
    }
    if (activePhase == combatDamagePhase && state.getDamageStep() >= 2) {
        advance(endOfCombatPhase);
    }
    // End of combat passes to the second main phase once it offered nothing, unless someone stops there.
    if (activePhase == endOfCombatPhase && state.isActive() && state.getDamageStep() >= 2 &&
        !hasStop(endOfCombatPhase)) {
        if (stepsWaitOnPlayer()) {
            hold(); // an end-of-combat trigger holds the hop to main 2
        } else {
            advance(main2Phase);
        }
    }
}

void Server_Game::setPhaseStops(int playerId, quint32 mask)
{
    QMutexLocker locker(&gameMutex);
    mask &= (1u << (END_PHASE + 1)) - 1;
    if (mask) {
        phaseStops.insert(playerId, mask);
    } else {
        phaseStops.remove(playerId);
    }
}

void Server_Game::notifyPhaseStops(int fromPhase, int toPhase)
{
    if (!gameStarted || activePlayer == -1 || phaseStops.isEmpty()) {
        return;
    }
    for (int phase = 0; phase <= END_PHASE; ++phase) {
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (stopsNotifiedThisTurn & (1 << phase))) {
            continue;
        }
        stopsNotifiedThisTurn |= 1 << phase;
        for (auto it = phaseStops.constBegin(); it != phaseStops.constEnd(); ++it) {
            if (!(it.value() & (1u << phase)) || !participants.contains(it.key())) {
                continue;
            }
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::PHASE_STOP);
            notice.set_value(phase);
            // One container for the stopper and the active player (one notice if they are the same), the stopper's id
            // on it; the replay records it once.
            GameEventContainer *cont = prepareGameEvent(notice, it.key());
            cont->set_game_id(gameId);
            for (auto *participant : participants.values()) {
                if (canSeePrivateEventsFor(participant, it.key()) ||
                    canSeePrivateEventsFor(participant, activePlayer)) {
                    participant->sendGameEvent(*cont);
                }
            }
            cont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
            cont->clear_game_id();
            currentReplay->add_event_list()->CopyFrom(*cont);
            delete cont;
        }
    }
}

void Server_Game::offerPhaseTriggers(int fromPhase, int toPhase, int turnPlayerId)
{
    if (!automateCardEffects || !gameStarted || turnPlayerId == -1) {
        return;
    }
    // The phases a Forge Phase$ can name (Untap and Cleanup stay manual). A judge can send any number, so the
    // list is walked rather than shifting by it.
    static constexpr int phases[] = {1, 2, 3, 4, 8, 9, END_PHASE};
    QList<TriggerEvent> events;
    for (const int phase : phases) {
        // Skipping ahead still passes through the phases in between (0 to 3 is upkeep, draw and main).
        const bool reached = fromPhase < toPhase ? (phase > fromPhase && phase <= toPhase) : phase == toPhase;
        if (!reached || (offeredPhasesThisTurn & (1 << phase))) {
            continue;
        }
        offeredPhasesThisTurn |= 1 << phase;
        TriggerEvent event;
        event.kind = rules::TriggerSpec::Event::Phase;
        event.phase = phase;
        event.turnPlayerId = turnPlayerId;
        event.controllerId = turnPlayerId;
        events.append(event);
    }
    if (events.isEmpty()) {
        return;
    }
    GameEventStorage ges;
    ::offerTriggers(this, events, ges);
    for (const TriggerEvent &event : events) {
        if (event.phase == 1 && commanderRules && initiativeId == turnPlayerId) {
            if (auto *holder = qobject_cast<Server_Player *>(getPlayers().value(turnPlayerId, nullptr));
                holder && !holder->getConceded()) {
                effecthandlers::offerInitiativeUpkeepVenture(this, holder, ges);
            }
        }
        if (event.phase == 3) {
            offerSagaDrawLore(this, turnPlayerId, ges); // after the draw step: the first main phase
        }
    }
    flushRulesState(ges);
    ges.sendToGame(this);
}

int Server_Game::getDesignationHolder(int designation) const
{
    switch (designation) {
        case Command_SetDesignation::MONARCH:
            return monarchId;
        case Command_SetDesignation::INITIATIVE:
            return initiativeId;
        default:
            return -1;
    }
}

void Server_Game::setDesignationHolder(int designation, int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    int *holder = designation == Command_SetDesignation::MONARCH      ? &monarchId
                  : designation == Command_SetDesignation::INITIATIVE ? &initiativeId
                                                                      : nullptr;
    if (!holder) {
        return;
    }
    pendingDesignations.remove(designation);
    const int previous = *holder;
    if (previous == playerId) {
        return;
    }
    *holder = playerId;

    for (int id : {previous, playerId}) {
        if (id == -1 || !participants.contains(id)) {
            continue;
        }
        Event_PlayerPropertiesChanged event;
        auto *properties = event.mutable_player_properties();
        if (designation == Command_SetDesignation::MONARCH) {
            properties->set_monarch(id == playerId);
        } else {
            properties->set_initiative(id == playerId);
        }
        ges.enqueueGameEvent(event, id);
    }
}

void Server_Game::passDesignationsFrom(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);

    if (citysBlessingHolders.contains(playerId)) {
        setCitysBlessing(playerId, false, ges); // non-exclusive: leaves the game with the player
    }

    for (int designation : {int(Command_SetDesignation::MONARCH), int(Command_SetDesignation::INITIATIVE)}) {
        if (getDesignationHolder(designation) != playerId) {
            continue;
        }
        // Rule 800.4a: the active player takes it; if the leaver was active, the next active player does.
        if (activePlayer != -1 && activePlayer != playerId) {
            setDesignationHolder(designation, activePlayer, ges);
        } else {
            setDesignationHolder(designation, -1, ges);
            pendingDesignations.insert(designation);
        }
    }
}

bool Server_Game::hasCitysBlessing(int playerId) const
{
    QMutexLocker locker(&gameMutex);
    return citysBlessingHolders.contains(playerId);
}

QSet<int> Server_Game::getCitysBlessingHolders() const
{
    QMutexLocker locker(&gameMutex);
    return citysBlessingHolders;
}

void Server_Game::setCitysBlessing(int playerId, bool has, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (has == citysBlessingHolders.contains(playerId)) {
        return;
    }
    if (has) {
        citysBlessingHolders.insert(playerId);
    } else {
        citysBlessingHolders.remove(playerId);
    }
    if (!participants.contains(playerId)) {
        return;
    }
    Event_PlayerPropertiesChanged event;
    event.mutable_player_properties()->set_citys_blessing(has);
    ges.enqueueGameEvent(event, playerId);
}

void Server_Game::clearAllCitysBlessing(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    const QList<int> holders = citysBlessingHolders.values();
    for (int id : holders) {
        setCitysBlessing(id, false, ges);
    }
}

namespace
{
/// MONARCH-DRAW: whether the replacement line @p line, held by a card @p controller controls, could change a single
/// draw made by the monarch in the end step. Only a line that provably cannot apply says no; anything the server does
/// not read (Hellbent, CheckSVar, Optional, a chosen player) counts as "could apply" so the draw stays with the player.
bool drawLineMayApply(const rules::ScriptAbility &line, const Server_Player *controller, const Server_Player *monarch)
{
    if (line.api != QLatin1String("Draw") && line.api != QLatin1String("DrawCards")) {
        return false;
    }
    if (line.param(QStringLiteral("Number")).trimmed() == QLatin1String("GE2")) {
        return false; // "draw two or more cards": this is one draw
    }
    if (line.has(QStringLiteral("ValidCause"))) {
        return false; // a cause the end-step draw does not have (Cycling)
    }
    if (line.has(QStringLiteral("ActivePhases")) &&
        !line.param(QStringLiteral("ActivePhases")).contains(QLatin1String("End"), Qt::CaseInsensitive)) {
        return false;
    }
    const QString validPlayer = line.param(QStringLiteral("ValidPlayer")).trimmed();
    const bool holderIsMonarch = controller == monarch;
    if (validPlayer == QLatin1String("You") && !holderIsMonarch) {
        return false;
    }
    if ((validPlayer == QLatin1String("Opponent") || validPlayer == QLatin1String("Player.Opponent")) &&
        holderIsMonarch) {
        return false;
    }
    if (line.param(QStringLiteral("PresentZone")) == QLatin1String("Library") &&
        line.param(QStringLiteral("PresentCompare")) == QLatin1String("EQ0") &&
        line.param(QStringLiteral("IsPresent")) == QLatin1String("Card.YouOwn") && controller) {
        const Server_CardZone *library = controller->getZones().value(ZoneNames::DECK);
        if (library && !library->getCards().isEmpty()) {
            return false; // "while your library has no cards in it"
        }
    }
    return true;
}

/// MONARCH-DRAW: a card whose replacement could change the monarch's end-step draw, or nullptr. A face-up battlefield
/// permanent or an effect with a Draw line that may apply (drawLineMayApply), or a card in the monarch's graveyard with
/// Dredge N while the library holds N cards. Interim helper until draws go through the replacement layer.
const Server_Card *
monarchDrawReplacer(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *monarch)
{
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        const Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (card->getFaceDown() || card->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *face = serverrules::faceOf(library, card);
            for (const rules::ScriptAbility &line : face ? face->replacements : QList<rules::ScriptAbility>()) {
                if (drawLineMayApply(line, controller, monarch)) {
                    return card;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &line : source.lines) {
            if (drawLineMayApply(line, source.controller, monarch)) {
                return source.card;
            }
        }
    }
    const Server_CardZone *deck = monarch->getZones().value(ZoneNames::DECK);
    const Server_CardZone *graveyard = monarch->getZones().value(ZoneNames::GRAVE);
    for (const Server_Card *card : graveyard ? graveyard->getCards() : QList<Server_Card *>()) {
        const rules::CardFace *face = serverrules::faceOf(library, card);
        for (const QString &keyword : face ? face->keywords : QStringList()) {
            if (!keyword.startsWith(QLatin1String("Dredge:"))) {
                continue;
            }
            bool ok = false;
            const int n = keyword.mid(7).split(QLatin1Char(' ')).first().toInt(&ok);
            if (!ok || (deck && deck->getCards().size() >= n)) {
                return card; // unreadable counts as "could apply"
            }
        }
    }
    return nullptr;
}
} // namespace

void Server_Game::runEndStepHooks()
{
    endStepHandled = true;
    if (monarchId == -1 || monarchId != activePlayer) {
        return;
    }
    auto *monarch = qobject_cast<Server_Player *>(getPlayers().value(monarchId));
    if (!monarch || monarch->getConceded()) {
        return;
    }
    Server_CardZone *deck = monarch->getZones().value(ZoneNames::DECK);
    if (!deck) {
        return;
    }
    GameEventStorage ges;
    // MONARCH-DRAW (CR 121.6, 614.11, 726): a replacement that could apply leaves the draw to the player, and the
    // empty-library announcement with it (a Laboratory Maniac style line would turn that draw into a win).
    if (automateCardEffects) {
        const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary();
        if (const Server_Card *replacer = library ? monarchDrawReplacer(this, *library, monarch) : nullptr) {
            gaplog::recordGap(this, QStringLiteral("refused:monarch-draw"), replacer->getName(), {},
                              QStringLiteral("Draw"), QStringLiteral("a replacement may change the end-step draw"),
                              QStringLiteral("monarch"));
            Event_GameLogNotice notice;
            notice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
            notice.set_card_name("Monarch draw");
            notice.set_reason(
                QStringLiteral("%1 may change this draw; draw by hand").arg(replacer->getName()).toStdString());
            ges.enqueueGameEvent(notice, monarchId);
            ges.sendToGame(this);
            return;
        }
    }
    if (deck->getCards().isEmpty()) {
        // Rule 704.5b / 724.2: attempting the monarch's end-step draw from an empty library loses the game.
        // Announced rather than enforced, matching life/poison/commander-damage loss checks.
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::EMPTY_LIBRARY_DRAW);
        ges.enqueueGameEvent(notice, monarchId);
        ges.sendToGame(this);
        return;
    }
    // The monarch draws a card at the beginning of their end step.
    Event_GameLogNotice notice;
    notice.set_notice_type(Event_GameLogNotice::MONARCH_DRAW);
    ges.enqueueGameEvent(notice, monarchId);
    monarch->drawCards(ges, 1);
    ges.sendToGame(this);
}

void Server_Game::runCleanupHooks(GameEventStorage &ges)
{
    auto *player = qobject_cast<Server_Player *>(getPlayers().value(activePlayer));
    if (!player || player->getConceded()) {
        return;
    }
    int maxHandSize = MAXIMUM_HAND_SIZE;
    bool unlimitedHandSize = false;
    if (automateCardEffects) {
        if (const rules::CardScriptLibrary *library = room->getServer()->getCardScriptLibrary()) {
            std::optional<int> fixed;
            int delta = 0;
            for (Server_Player *controller : serverrules::livePlayers(this)) {
                const Server_CardZone *table = controller->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                const bool isSelf = controller == player;
                for (const Server_Card *card : table->getCards()) {
                    if (card->getFaceDown() || card->isOfferedTrigger()) {
                        continue;
                    }
                    const rules::CardFace *face = serverrules::faceOf(*library, card);
                    if (!face) {
                        continue;
                    }
                    for (const rules::ScriptAbility &ability : face->statics) {
                        const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(ability);
                        if (!hs.isSupported()) {
                            continue;
                        }
                        const bool affects = (hs.target == rules::HandSizeStatic::Player) ||
                                             (hs.target == rules::HandSizeStatic::You && isSelf) ||
                                             (hs.target == rules::HandSizeStatic::Opponent && !isSelf);
                        if (!affects) {
                            continue;
                        }
                        if (hs.kind == rules::HandSizeStatic::SetUnlimited) {
                            unlimitedHandSize = true;
                        } else if (hs.kind == rules::HandSizeStatic::SetFixed) {
                            fixed = hs.value;
                        } else if (hs.kind == rules::HandSizeStatic::Raise) {
                            delta += hs.value;
                        }
                    }
                }
            }
            // The statics of an Effect (an emblem, or one lasting a turn), read after the battlefield ones.
            for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(this, *library)) {
                const rules::HandSizeStatic hs = rules::HandSizeStatic::parse(effect.ability);
                if (!hs.isSupported() || !effect.controller) {
                    continue;
                }
                const bool isSelf = effect.controller == player;
                const bool affects = (hs.target == rules::HandSizeStatic::Player) ||
                                     (hs.target == rules::HandSizeStatic::You && isSelf) ||
                                     (hs.target == rules::HandSizeStatic::Opponent && !isSelf);
                if (!affects) {
                    continue;
                }
                if (hs.kind == rules::HandSizeStatic::SetUnlimited) {
                    unlimitedHandSize = true;
                } else if (hs.kind == rules::HandSizeStatic::SetFixed) {
                    fixed = hs.value;
                } else if (hs.kind == rules::HandSizeStatic::Raise) {
                    delta += hs.value;
                }
            }
            if (!unlimitedHandSize) {
                maxHandSize = qMax(0, fixed.value_or(MAXIMUM_HAND_SIZE) + delta);
            }
        }
    }
    if (unlimitedHandSize) {
        return;
    }
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    const int handSize = hand ? hand->getCards().size() : 0;
    if (handSize > maxHandSize) {
        Event_GameLogNotice notice;
        notice.set_notice_type(Event_GameLogNotice::HAND_SIZE_EXCEEDED);
        notice.set_value(handSize);
        ges.enqueueGameEvent(notice, activePlayer);
    }
}

qint64 Server_Game::generateArrowId()
{
    return nextArrowId++;
}

void Server_Game::removeArrows(int newPhase, bool force)
{
    QMutexLocker locker(&gameMutex);

    for (auto *anyPlayer : getPlayers().values()) {
        for (auto *arrowToDelete : anyPlayer->getArrows().values()) { // values creates a copy
            if (force || arrowToDelete->checkPhaseDeletion(newPhase)) {
                Event_DeleteArrow event;
                event.set_arrow_id(arrowToDelete->getId());
                sendGameEventContainer(prepareGameEvent(event, anyPlayer->getPlayerId()));

                anyPlayer->deleteArrow(arrowToDelete->getId());
            }
        }
    }
}

bool Server_Game::passTurn()
{
    QMutexLocker locker(&gameMutex);

    // A pass-turn halts at the first phase it would skip on which another player has a stop. Each phase halts at
    // most once per turn (stopsNotifiedThisTurn), so the next pass goes through. Independent of automateCardEffects:
    // a stop is something a player turned on.
    if (gameStarted && activePlayer != -1) {
        const auto players = getPlayers();
        const Server_AbstractPlayer *outgoing = players.value(activePlayer);
        const auto othersStopAt = [this, &players](int phase) {
            for (auto it = phaseStops.constBegin(); it != phaseStops.constEnd(); ++it) {
                if (it.key() == activePlayer || !(it.value() & (1u << phase))) {
                    continue;
                }
                const Server_AbstractPlayer *stopper = players.value(it.key());
                if (participants.contains(it.key()) && !(stopper && stopper->getConceded())) {
                    return true;
                }
            }
            return false;
        };
        if (outgoing && !outgoing->getConceded()) {
            for (int phase = activePhase + 1; phase <= END_PHASE; ++phase) {
                if ((stopsNotifiedThisTurn & (1 << phase)) || !othersStopAt(phase)) {
                    continue;
                }
                setActivePhase(phase);
                if (activePhase > phase && !othersStopAt(activePhase)) {
                    phase = activePhase; // SKIP-PHASE: the phase with the stop is skipped, so the pass goes on
                    continue;
                }
                return true;
            }
        }
    }
    nextTurn();
    return false;
}

void Server_Game::nextTurn()
{
    QMutexLocker locker(&gameMutex);

    if (participants.isEmpty()) {
        qWarning() << "Server_Game::nextTurn was called while players is empty; gameId = " << gameId;
        return;
    }

    auto players = getPlayers();

    // A turn passed before its end step still had one: offer the phases it skipped, for the outgoing player.
    // Game start (no active player), leaving and conceding don't get here with a live outgoing player.
    if (gameStarted && activePlayer != -1) {
        Server_AbstractPlayer *outgoing = players.value(activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            offerPhaseTriggers(activePhase, END_PHASE, activePlayer);
            // Stops for the phases it skips too (the end step); Cockatrice has no phase number for cleanup.
            notifyPhaseStops(activePhase, END_PHASE);
        }
    }

    // Commander rules: finish the outgoing turn (end step if it was skipped, then cleanup) before the next
    // one starts, so the log reads in order. A conceding player's zones are already gone, so skip them.
    if (commanderRules && gameStarted && activePlayer != -1) {
        Server_AbstractPlayer *outgoing = players.value(activePlayer);
        if (outgoing && !outgoing->getConceded()) {
            if (!endStepHandled) {
                runEndStepHooks();
            }
            GameEventStorage ges;
            runCleanupHooks(ges);
            ges.sendToGame(this);
        }
    }

    // Advance in seat order, not id order, so shuffles/reorders change the
    // turn sequence while ids stay stable.
    QList<int> keys;
    keys.reserve(players.size());
    for (int id : seatOrder) {
        if (players.contains(id)) {
            keys.append(id);
        }
    }
    for (int id : players.keys()) {
        if (!keys.contains(id)) {
            keys.append(id);
        }
    }
    // CR 500.7: extra turns go first, the most recently added one before the others. A turn its player skips
    // (500.11) is not taken, and the next one in the queue is.
    while (!extraTurnQueue.isEmpty()) {
        const int extraPlayer = extraTurnQueue.takeLast();
        Server_AbstractPlayer *extra = players.value(extraPlayer);
        if (!extra || extra->getConceded() || takeSkippedTurn(extraPlayer)) {
            continue;
        }
        rolledFirstPlayer = -1;
        startingExtraTurn = true;
        setActivePlayer(extraPlayer);
        startingExtraTurn = false;
        return;
    }
    int listPos = -1;
    if (activePlayer != -1) {
        // The seat order resumes after the last regular turn, not after an extra turn.
        listPos = keys.indexOf(lastRegularTurnPlayer != -1 ? lastRegularTurnPlayer : activePlayer);
    } else if (keys.contains(rolledFirstPlayer)) {
        // Step from the seat before the roll-off winner so the loop below lands on them.
        listPos = keys.indexOf(rolledFirstPlayer) + (turnOrderReversed ? 1 : -1);
    }
    rolledFirstPlayer = -1;
    do {
        if (turnOrderReversed) {
            --listPos;
            if (listPos < 0) {
                listPos = keys.size() - 1;
            }
        } else {
            ++listPos;
            if (listPos == keys.size()) {
                listPos = 0;
            }
        }
    } while (players.value(keys[listPos])->getConceded() || takeSkippedTurn(keys[listPos]));

    // CR 800.4m: the seats of players who left (or conceded) between the last turn and this one are passed over, but
    // their turns would have begun: effects waiting for them end there, in turn order.
    pendingSkippedSeats.clear();
    const QList<int> &history = seatHistory.isEmpty() ? keys : seatHistory;
    const int from = lastRegularTurnPlayer != -1 ? lastRegularTurnPlayer : activePlayer;
    int pos = history.indexOf(from);
    if (activePlayer != -1 && pos >= 0 && history.contains(keys[listPos])) {
        for (int step = 0; step < history.size(); ++step) {
            pos = turnOrderReversed ? (pos + history.size() - 1) % history.size() : (pos + 1) % history.size();
            const int seat = history.at(pos);
            if (seat == keys[listPos]) {
                break;
            }
            const Server_AbstractPlayer *there = players.value(seat, nullptr);
            if (!there || there->getConceded()) {
                pendingSkippedSeats.append(seat);
            }
        }
    }

    setActivePlayer(keys[listPos]);
}

void Server_Game::addExtraTurns(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    for (int i = 0; i < count; ++i) {
        extraTurnQueue.append(playerId);
    }
}

bool Server_Game::removeExtraTurns(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    if (extraTurnQueue.count(playerId) < count) {
        return false;
    }
    for (int i = 0; i < count; ++i) {
        extraTurnQueue.removeAt(extraTurnQueue.lastIndexOf(playerId));
    }
    return true;
}

void Server_Game::addTurnsToSkip(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    turnsToSkip[playerId] += count;
}

bool Server_Game::removeTurnsToSkip(int playerId, int count)
{
    QMutexLocker locker(&gameMutex);
    const int left = turnsToSkip.value(playerId, 0);
    if (left < count) {
        return false;
    }
    if (left == count) {
        turnsToSkip.remove(playerId);
    } else {
        turnsToSkip[playerId] = left - count;
    }
    return true;
}

bool Server_Game::takeSkippedTurn(int playerId)
{
    const int left = turnsToSkip.value(playerId, 0);
    if (left <= 0) {
        return false;
    }
    removeTurnsToSkip(playerId, 1);
    return true;
}

int Server_Game::addExtraPhase(int afterPhase,
                               int startPhase,
                               int exitPhase,
                               int followedByPhase,
                               int count,
                               std::function<void()> onStart)
{
    QMutexLocker locker(&gameMutex);
    ExtraPhaseEntry entry;
    entry.id = nextExtraPhaseId++;
    entry.afterPhase = afterPhase;
    entry.startPhase = startPhase;
    entry.exitPhase = exitPhase;
    entry.followedByPhase = followedByPhase;
    entry.remaining = count;
    entry.onStart = std::move(onStart);
    extraPhaseQueue.append(entry);
    extraPhasesDirty = true;
    return entry.id;
}

bool Server_Game::removeExtraPhase(int id)
{
    QMutexLocker locker(&gameMutex);
    for (int i = 0; i < extraPhaseQueue.size(); ++i) {
        if (extraPhaseQueue.at(i).id != id) {
            continue;
        }
        if (extraPhaseQueue.at(i).active) {
            return false;
        }
        extraPhaseQueue.removeAt(i);
        extraPhasesDirty = true;
        return true;
    }
    return false;
}

bool Server_Game::extraPhaseStarted(int id) const
{
    for (const ExtraPhaseEntry &entry : extraPhaseQueue) {
        if (entry.id == id) {
            return entry.active;
        }
    }
    return true; // gone: every copy already ran
}

void Server_Game::forgetPhasesReached(int firstPhase, int lastPhase)
{
    // An extra phase is a new step of its own (CR 500.8): its "at the beginning of" triggers and phase stops happen
    // again, though the same step earlier this turn already used them.
    for (int phase = qMax(0, firstPhase); phase <= lastPhase && phase < 31; ++phase) {
        offeredPhasesThisTurn &= ~(1 << phase);
        stopsNotifiedThisTurn &= ~(1 << phase);
    }
}

int Server_Game::addPhaseSkip(int playerId, int firstPhase, int lastPhase, PhaseSkipSpan span)
{
    QMutexLocker locker(&gameMutex);
    PhaseSkipEntry entry;
    entry.id = nextPhaseSkipId++;
    entry.playerId = playerId;
    entry.firstPhase = firstPhase;
    entry.lastPhase = lastPhase;
    entry.span = span;
    entry.live = span != PhaseSkipSpan::WholeNextTurn;
    phaseSkips.append(entry);
    return entry.id;
}

bool Server_Game::removePhaseSkip(int id)
{
    QMutexLocker locker(&gameMutex);
    return phaseSkips.removeIf([id](const PhaseSkipEntry &entry) { return entry.id == id && !entry.used; }) > 0;
}

bool Server_Game::phaseSkipUnused(int id) const
{
    for (const PhaseSkipEntry &entry : phaseSkips) {
        if (entry.id == id) {
            return !entry.used;
        }
    }
    return false; // used up, or over with its turn
}

int Server_Game::getPhaseSkipCount(int playerId) const
{
    int count = 0;
    for (const PhaseSkipEntry &entry : phaseSkips) {
        count += entry.playerId == playerId ? 1 : 0;
    }
    return count;
}

void Server_Game::turnOverPhaseSkips()
{
    phaseSkips.removeIf([](const PhaseSkipEntry &entry) { return entry.live && entry.span != PhaseSkipSpan::NextOne; });
    for (PhaseSkipEntry &entry : phaseSkips) {
        entry.live = entry.live || entry.playerId == activePlayer;
    }
}

int Server_Game::takePhaseSkip(int origin, int newPhase)
{
    if (!automateCardEffects || !gameStarted) {
        return -1;
    }
    // One skip is used per step or phase skipped (CR 614.10a: two "skip your next" effects skip the next two). With
    // several to choose from the affected player would spend the lasting one first (the enum's order), then the oldest.
    int best = -1;
    for (int i = 0; i < phaseSkips.size(); ++i) {
        const PhaseSkipEntry &entry = phaseSkips.at(i);
        if (!entry.live || entry.playerId != activePlayer || origin >= entry.firstPhase ||
            newPhase < entry.firstPhase || newPhase > entry.lastPhase) {
            continue;
        }
        if (best == -1 || entry.span < phaseSkips.at(best).span) {
            best = i;
        }
    }
    if (best == -1) {
        return -1;
    }
    const PhaseSkipEntry taken = phaseSkips.at(best);
    if (taken.span == PhaseSkipSpan::NextOne || taken.span == PhaseSkipSpan::NextOneThisTurn) {
        phaseSkips.removeAt(best);
    } else {
        phaseSkips[best].used = true;
    }
    // Nothing happens in a skipped step: no "at the beginning of" offers and no stop notices for it.
    for (int phase = taken.firstPhase; phase <= taken.lastPhase; ++phase) {
        offeredPhasesThisTurn |= 1 << phase;
        stopsNotifiedThisTurn |= 1 << phase;
    }
    return taken.lastPhase;
}

int Server_Game::redirectPhase(int intendedPhase)
{
    // Extra phases come first: one inserted before the regular phase is the next one, so it is what a pending skip
    // skips. A skipped phase is then left at its end like one that was played, which brings the next inserted phase
    // or the place the game was headed to; that one may be skipped too. Each round uses up a skip or an inserted copy.
    int fromPhase = activePhase;
    while (true) {
        ExtraPhaseRedirect redirect;
        redirect.origin = fromPhase;
        const int newPhase = takeExtraPhaseRedirect(fromPhase, intendedPhase, redirect);
        const int skippedTo = takePhaseSkip(redirect.origin, newPhase);
        if (skippedTo == -1) {
            return newPhase;
        }
        startingExtraPhase = {}; // a skipped extra phase never begins
        fromPhase = redirect.began ? qMin(redirect.exitPhase, skippedTo) : skippedTo;
        intendedPhase = fromPhase + 1;
    }
}

int Server_Game::takeExtraPhaseRedirect(int fromPhase, int intendedPhase, ExtraPhaseRedirect &redirect)
{
    const auto begin = [this, &redirect](const ExtraPhaseEntry &entry) {
        redirect.began = true;
        redirect.exitPhase = entry.exitPhase;
        redirect.origin = -1;
        extraPhasesDirty = true;
        startingExtraPhase = entry.onStart;
        forgetPhasesReached(entry.startPhase, entry.exitPhase);
        return entry.startPhase;
    };
    for (int i = 0; i < extraPhaseQueue.size(); ++i) {
        ExtraPhaseEntry &entry = extraPhaseQueue[i];
        // Leaving the insertion point forward, with a copy still owed: jump to the extra phase's start instead,
        // remembering what the game was headed to so a later default resume can go there instead of wherever the
        // inserted phase's own normal successor would otherwise be.
        if (!entry.active && entry.afterPhase == fromPhase && intendedPhase > fromPhase && entry.remaining > 0) {
            entry.capturedResumePhase = intendedPhase;
            --entry.remaining;
            entry.active = true;
            return begin(entry);
        }
        // Leaving the inserted phase(s) forward: another copy if one is still owed, else resume and drop the entry.
        if (entry.active && entry.exitPhase == fromPhase && intendedPhase > fromPhase) {
            if (entry.remaining > 0) {
                --entry.remaining;
                return begin(entry);
            }
            const int resumePhase = entry.followedByPhase != -1 ? entry.followedByPhase : entry.capturedResumePhase;
            redirect.origin = entry.followedByPhase != -1 ? -1 : entry.afterPhase;
            extraPhaseQueue.removeAt(i);
            extraPhasesDirty = true;
            return resumePhase;
        }
    }
    return intendedPhase;
}

int Server_Game::rollForFirstPlayer(const QList<int> &seatedIds, GameEventStorage &ges)
{
    QList<int> contenders = seatedIds;
    for (int round = 0; contenders.size() > 1 && round < MAX_FIRST_PLAYER_ROLLS; ++round) {
        int best = 0;
        QList<int> leaders;
        for (int id : contenders) {
            const int roll = static_cast<int>(rng->rand(1, 20));
            Event_RollDie event;
            event.set_sides(20);
            event.set_value(roll);
            event.add_values(roll);
            ges.enqueueGameEvent(event, id);
            if (roll > best) {
                best = roll;
                leaders = {id};
            } else if (roll == best) {
                leaders.append(id);
            }
        }
        contenders = leaders;
    }
    return contenders.value(0, -1);
}

void Server_Game::stackCardAdded(int playerId, int cardId)
{
    const StackRef ref{playerId, cardId};
    stackOrder.removeAll(ref);
    if (hasLastRemovedStack && lastRemovedStack == ref) {
        // Same card re-entering a stack in this command (an owner reordering): keep its slot.
        stackOrder.insert(qBound(0, lastRemovedStackIndex, int(stackOrder.size())), ref);
    } else {
        stackOrder.append(ref);
    }
    hasLastRemovedStack = false;
    stackDirty = true;
}

void Server_Game::stackCardRemoved(int playerId, int cardId)
{
    const StackRef ref{playerId, cardId};
    const int index = int(stackOrder.indexOf(ref));
    if (index < 0) {
        return;
    }
    stackOrder.removeAt(index);
    hasLastRemovedStack = true;
    lastRemovedStack = ref;
    lastRemovedStackIndex = index;
    stackDirty = true;
}

void Server_Game::stackPurgePlayer(int playerId)
{
    const qsizetype before = stackOrder.size();
    stackOrder.removeIf([playerId](const StackRef &ref) { return ref.playerId == playerId; });
    hasLastRemovedStack = false;
    if (stackOrder.size() != before) {
        stackDirty = true;
    }
}

void Server_Game::setStackSlot(int playerId, int cardId, int index)
{
    const StackRef ref{playerId, cardId};
    if (index < 0 || !stackOrder.contains(ref)) {
        return;
    }
    stackOrder.removeAll(ref);
    stackOrder.insert(qBound(0, index, int(stackOrder.size())), ref);
    stackDirty = true;
}

int Server_Game::globalStackIndexOf(int playerId, int cardId) const
{
    return int(stackOrder.indexOf(StackRef{playerId, cardId}));
}

void Server_Game::flushRulesState(GameEventStorage &ges)
{
    hasLastRemovedStack = false;
    if (stackDirty) {
        stackDirty = false;
        Event_StackChanged event;
        for (const StackRef &ref : stackOrder) {
            StackEntry *entry = event.add_stack_order();
            entry->set_player_id(ref.playerId);
            entry->set_card_id(ref.cardId);
        }
        ges.enqueueGameEvent(event, -1);
    }
    if (extraPhasesDirty) {
        extraPhasesDirty = false;
        Event_GameStateChanged stateEvent;
        stateEvent.set_turn_order_reversed(turnOrderReversed);
        for (int i = extraTurnQueue.size() - 1; i >= 0; --i) {
            stateEvent.add_extra_turn_players(extraTurnQueue.at(i));
        }
        for (auto it = turnsToSkip.constBegin(); it != turnsToSkip.constEnd(); ++it) {
            for (int n = 0; n < it.value(); ++n) {
                stateEvent.add_skip_turn_players(it.key());
            }
        }
        for (const ExtraPhaseEntry &entry : extraPhaseQueue) {
            for (int n = 0; n < entry.remaining; ++n) {
                stateEvent.add_extra_phases(entry.startPhase);
            }
        }
        ges.enqueueGameEvent(stateEvent, -1);
    }
}

void Server_Game::flushRulesState()
{
    if (!stackDirty && !extraPhasesDirty) {
        hasLastRemovedStack = false;
        return;
    }
    GameEventStorage ges;
    flushRulesState(ges);
    ges.sendToGame(this);
}

void Server_Game::createGameJoinedEvent(Server_AbstractParticipant *joiningParticipant,
                                        ResponseContainer &rc,
                                        bool resuming)
{
    Event_GameJoined event1;
    getInfo(*event1.mutable_game_info());
    event1.set_host_id(hostId);
    event1.set_player_id(joiningParticipant->getPlayerId());
    event1.set_spectator(joiningParticipant->isSpectator());
    event1.set_judge(joiningParticipant->isJudge());
    event1.set_resuming(resuming);
    if (resuming) {
        const QStringList &allGameTypes = room->getGameTypes();
        for (int i = 0; i < allGameTypes.size(); ++i) {
            ServerInfo_GameType *newGameType = event1.add_game_types();
            newGameType->set_game_type_id(i);
            newGameType->set_description(allGameTypes[i].toStdString());
        }
    }
    rc.enqueuePostResponseItem(ServerMessage::SESSION_EVENT, Server_AbstractUserInterface::prepareSessionEvent(event1));

    Event_GameStateChanged event2;
    event2.set_seconds_elapsed(secondsElapsed);
    event2.set_game_started(gameStarted);
    event2.set_active_player_id(activePlayer);
    event2.set_active_phase(activePhase);

    bool omniscient = (joiningParticipant->isSpectator() && spectatorsSeeEverything) || joiningParticipant->isJudge();
    fillRulesGameState(event2, joiningParticipant, omniscient);
    for (auto *participant : getParticipantsInSeatOrder()) {
        participant->getInfo(event2.add_player_list(), joiningParticipant, omniscient, true);
    }

    rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(event2, -1));

    // A prerelease event lobby: someone joining or reconnecting after round 1 started gets the current pairings and
    // standings, which were only broadcast when they changed (webatrice: the lobby showed "waiting for round 1").
    if (prereleaseEvent) {
        if (const auto event = room->getPrereleaseEvent(gameId)) {
            Event_PrereleasePairings pairings;
            Event_PrereleaseStandings standings;
            if (event->lastSent(pairings, standings)) {
                rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(pairings, -1));
                rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER, prepareGameEvent(standings, -1));
            }
        }
    }

    // A newly joined player never saw the "Player X has loaded a deck" messages
    // (they are only broadcast when a deck is selected), so replay a deck-select
    // context for every player that already has a deck loaded. It is delivered
    // privately to the joining participant, whose client renders it as a log
    // entry in the same way as a fresh deck selection. Skipped on reconnect
    // (resuming) — the player already saw these — and once the game has started,
    // when the message is no longer useful and would only spam the log.
    if (!resuming && !gameStarted) {
        for (auto *participant : participants.values()) {
            if (participant == joiningParticipant) {
                continue;
            }
            auto *deckOwner = qobject_cast<Server_Player *>(participant);
            if (deckOwner == nullptr) {
                continue;
            }
            const DeckList *deckList = deckOwner->getDeckList();
            if (deckList == nullptr) {
                continue;
            }

            Event_PlayerPropertiesChanged event;
            event.mutable_player_properties()->set_sideboard_locked(deckOwner->getSideboardLocked());
            event.mutable_player_properties()->set_deck_hash(deckList->getDeckHash().toStdString());

            Context_DeckSelect deckSelect;
            deckSelect.set_deck_hash(deckList->getDeckHash().toStdString());
            deckSelect.set_sideboard_size(deckList->getSideboardSize());
            if (getShareDecklistsOnLoad()) {
                deckSelect.set_deck_list(deckList->writeToString_Native().toStdString());
            }

            GameEventContext context;
            context.GetReflection()
                ->MutableMessage(&context, deckSelect.GetDescriptor()->FindExtensionByName("ext"))
                ->CopyFrom(deckSelect);

            rc.enqueuePostResponseItem(ServerMessage::GAME_EVENT_CONTAINER,
                                       prepareGameEvent(event, deckOwner->getPlayerId(), &context));
        }
    }
}

bool Server_Game::canSeePrivateEventsFor(const Server_AbstractParticipant *participant, int privatePlayerId) const
{
    return participant->getPlayerId() == privatePlayerId               // same player
           || participant->isJudge()                                   // judges see everything
           || (participant->isSpectator() && spectatorsSeeEverything); // spectators see everything
}

void Server_Game::sendGameEventContainer(GameEventContainer *cont,
                                         GameEventStorageItem::EventRecipients recipients,
                                         int privatePlayerId)
{
    QMutexLocker locker(&gameMutex);

    cont->set_game_id(gameId);
    for (auto *participant : participants.values()) {
        const bool playerPrivate = canSeePrivateEventsFor(participant, privatePlayerId);
        if ((recipients.testFlag(GameEventStorageItem::SendToPrivate) && playerPrivate) ||
            (recipients.testFlag(GameEventStorageItem::SendToOthers) && !playerPrivate)) {
            participant->sendGameEvent(*cont);
        }
    }
    if (recipients.testFlag(GameEventStorageItem::SendToPrivate)) {
        cont->set_seconds_elapsed(secondsElapsed - startTimeOfThisGame);
        cont->clear_game_id();
        currentReplay->add_event_list()->CopyFrom(*cont);
    }

    delete cont;
}

GameEventContainer *
Server_Game::prepareGameEvent(const ::google::protobuf::Message &gameEvent, int playerId, GameEventContext *context)
{
    auto *cont = new GameEventContainer;
    cont->set_game_id(gameId);
    if (context) {
        cont->mutable_context()->CopyFrom(*context);
    }
    GameEvent *event = cont->add_event_list();
    if (playerId != -1) {
        event->set_player_id(playerId);
    }
    event->GetReflection()
        ->MutableMessage(event, gameEvent.GetDescriptor()->FindExtensionByName("ext"))
        ->CopyFrom(gameEvent);
    return cont;
}

void Server_Game::getInfo(ServerInfo_Game &result) const
{
    QMutexLocker locker(&gameMutex);

    result.set_room_id(room->getId());
    result.set_game_id(gameId);
    if (gameClosed) {
        result.set_closed(true);
    } else {
        for (auto type : gameTypes) {
            result.add_game_types(type);
        }

        result.set_max_players(getMaxPlayers());
        result.set_description(getDescription().toStdString());
        result.set_with_password(!getPassword().isEmpty());
        result.set_player_count(getPlayerCount());
        result.set_started(gameStarted);
        result.mutable_creator_info()->CopyFrom(*getCreatorInfo());
        const Server_AbstractParticipant *host = participants.value(hostId, nullptr);
        if (host != nullptr) {
            host->copyUserInfo(*result.mutable_host_info(), false);
        } else {
            result.mutable_host_info()->CopyFrom(*getCreatorInfo());
        }
        result.set_only_buddies(onlyBuddies);
        result.set_only_registered(onlyRegistered);
        result.set_spectators_allowed(getSpectatorsAllowed());
        result.set_spectators_need_password(getSpectatorsNeedPassword());
        result.set_spectators_can_chat(spectatorsCanTalk);
        result.set_spectators_omniscient(spectatorsSeeEverything);
        result.set_share_decklists_on_load(shareDecklistsOnLoad);
        result.set_shuffle_players(shufflePlayers);
        result.set_commander_rules(commanderRules);
        result.set_automate_card_effects(automateCardEffects);
        if (prereleaseEvent) {
            result.set_prerelease_event(true);
        }
        if (prereleaseEventId >= 0) {
            result.set_prerelease_event_id(prereleaseEventId);
        }
        result.set_rules_capabilities(
            serverrules::rulesCapabilities(room->getServer()->getCardScriptLibrary(), automateCardEffects));
        result.set_spectators_count(getSpectatorCount());
        result.set_start_time(startTime.toSecsSinceEpoch());
    }
}

void Server_Game::returnCardsFromPlayer(GameEventStorage &ges, Server_AbstractPlayer *player)
{
    QMutexLocker locker(&gameMutex);
    // Return cards to their rightful owners before conceding the game
    static const QRegularExpression ownerRegex{"Owner: ?([^\n]+)"};
    const auto &playerTable = player->getZones().value(ZoneNames::TABLE);
    for (const auto &card : playerTable->getCards()) {
        if (card == nullptr) {
            continue;
        }

        const auto &regexResult = ownerRegex.match(card->getAnnotation());
        if (!regexResult.hasMatch()) {
            continue;
        }

        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());

        for (const auto *otherPlayer : getPlayers()) {
            if (otherPlayer == nullptr || otherPlayer->getUserInfo() == nullptr) {
                continue;
            }

            const auto &ownerToReturnTo = regexResult.captured(1);
            const auto &correctOwner = QString::compare(QString::fromStdString(otherPlayer->getUserInfo()->name()),
                                                        ownerToReturnTo, Qt::CaseInsensitive) == 0;
            if (!correctOwner) {
                continue;
            }

            const auto &targetZone = otherPlayer->getZones().value(ZoneNames::TABLE);

            if (playerTable == nullptr || targetZone == nullptr) {
                continue;
            }

            mutators::moveCard(player, ges, playerTable, QList<const CardToMove *>() << &cardToMove, targetZone, 0, 0,
                               false);
            break;
        }
    }
}

void Server_Game::setDeckValidationStrategy(Server_DeckValidationStrategy *strategy)
{
    deckValidationStrategy.reset(strategy);
}

void Server_Game::setMatchResultStrategy(Server_MatchResultStrategy *strategy)
{
    matchResultStrategy.reset(strategy);
}

Response::ResponseCode Server_Game::offerDraw(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    auto *match = dynamic_cast<Server_PrereleaseMatchResult *>(matchResultStrategy.data());
    if (!match || match->isDecided()) {
        return Response::RespFunctionNotAllowed;
    }
    if (drawOfferedBy == playerId) {
        return Response::RespOk;
    }
    drawOfferedBy = playerId;
    Event_DrawOffer offer;
    offer.set_player_id(playerId);
    ges.enqueueGameEvent(offer, playerId);
    return Response::RespOk;
}

Response::ResponseCode Server_Game::acceptDraw(int playerId, GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    auto *match = dynamic_cast<Server_PrereleaseMatchResult *>(matchResultStrategy.data());
    if (!match || match->isDecided()) {
        return Response::RespFunctionNotAllowed;
    }
    if (drawOfferedBy < 0 || drawOfferedBy == playerId) {
        return Response::RespContextError; // nothing to accept, or your own offer
    }
    drawOfferedBy = -1;
    Event_DrawOffer cleared;
    ges.enqueueGameEvent(cleared, playerId);
    match->agreeDraw(this);
    // The match is over: close it like a decided match (stopGameIfFinished).
    sendGameEventContainer(prepareGameEvent(Event_GameClosed(), -1));
    gameClosed = true;
    deleteLater();
    return Response::RespOk;
}

void Server_Game::withdrawDrawOffer(GameEventStorage &ges)
{
    QMutexLocker locker(&gameMutex);
    if (drawOfferedBy < 0) {
        return;
    }
    const int offeredBy = drawOfferedBy;
    drawOfferedBy = -1;
    Event_DrawOffer cleared;
    ges.enqueueGameEvent(cleared, offeredBy);
}

void Server_Game::setPrereleaseMatch(int eventId, const QStringList &players)
{
    prereleaseEventId = eventId;
    reservedPlayers = players;
    deckValidationStrategy.reset(new Server_PrereleaseDeckValidation(eventId));
}
