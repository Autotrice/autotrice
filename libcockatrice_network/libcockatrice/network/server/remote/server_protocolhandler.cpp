#include "server_protocolhandler.h"

#include "server_draft_event.h"
#include "server_prerelease_event.h"

// Challenge-response nonces are valid for at most one minute from issuance.
static constexpr qint64 kAuthNonceLifetimeSeconds = 60;

#include "game/game_config.h"
#include "game/server_abstract_participant.h"
#include "game/server_game.h"
#include "game/server_rules_capabilities.h"
#include "libcockatrice/protocol/pb/admin_commands.pb.h"
#include "libcockatrice/protocol/pb/developer_commands.pb.h"
#include "libcockatrice/protocol/pb/game_commands.pb.h"
#include "libcockatrice/protocol/pb/game_event_container.pb.h"
#include "libcockatrice/protocol/pb/moderator_commands.pb.h"
#include "libcockatrice/protocol/pb/room_commands.pb.h"
#include "libcockatrice/protocol/pb/room_event.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_chat_message.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_game.pb.h"
#include "libcockatrice/protocol/pb/serverinfo_room_channel.pb.h"
#include "libcockatrice/protocol/pb/session_commands.pb.h"
#include "libcockatrice/protocol/pb/session_event.pb.h"
#include "server_database_interface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "serverinfo_user_container.h"

#include <QChar>
#include <QDateTime>
#include <QDebug>
#include <QListIterator>
#include <QMapIterator>
#include <QMutexLocker>
#include <QPair>
#include <QReadLocker>
#include <QReadWriteLock>
#include <QRecursiveMutex>
#include <QSet>
#include <QSharedPointer>
#include <QtGlobal>
#include <QtMath>
#include <google/protobuf/repeated_ptr_field.h>
#include <libcockatrice/protocol/debug_pb_message.h>
#include <libcockatrice/protocol/featureset.h>
#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prerelease_pool.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support_batch.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_list_rooms.pb.h>
#include <libcockatrice/protocol/pb/event_notify_user.pb.h>
#include <libcockatrice/protocol/pb/event_room_channel_say.pb.h>
#include <libcockatrice/protocol/pb/event_room_say.pb.h>
#include <libcockatrice/protocol/pb/event_server_message.pb.h>
#include <libcockatrice/protocol/pb/event_user_message.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_card_support_batch.pb.h>
#include <libcockatrice/protocol/pb/response_draft.pb.h>
#include <libcockatrice/protocol/pb/response_get_games_of_user.pb.h>
#include <libcockatrice/protocol/pb/response_get_user_info.pb.h>
#include <libcockatrice/protocol/pb/response_join_room.pb.h>
#include <libcockatrice/protocol/pb/response_list_users.pb.h>
#include <libcockatrice/protocol/pb/response_login.pb.h>
#include <libcockatrice/protocol/pb/response_prerelease_pool.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rules/commander_party.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <qlogging.h>
#include <string>
#include <utility>

Server_ProtocolHandler::Server_ProtocolHandler(Server *_server,
                                               Server_DatabaseInterface *_databaseInterface,
                                               QObject *parent,
                                               MonotonicClock *_clock)
    : QObject(parent), Server_AbstractUserInterface(_server), deleted(false), databaseInterface(_databaseInterface),
      authState(NotLoggedIn), usingRealPassword(false), passwordChangePending(false), acceptsUserListChanges(false),
      acceptsRoomListChanges(false), idleClientWarningSent(false), clock(_clock != nullptr ? _clock : &ownedClock),
      lastDataMs(0), lastActionMs(0)
{
    lastDataMs = clock->elapsedMs();
    lastActionMs = lastDataMs;

    connect(server, &Server::pingClockTimeout, this, &Server_ProtocolHandler::pingClockTimeout);
}

Server_ProtocolHandler::~Server_ProtocolHandler()
{
}

int Server_ProtocolHandler::getLastCommandTime() const
{
    return static_cast<int>((clock->elapsedMs() - lastDataMs) / 1000);
}

void Server_ProtocolHandler::setAuthNonce(const QByteArray &nonce, const QString &userName)
{
    authNonce = nonce;
    authNonceUser = userName;
    authNonceCreated = QDateTime::currentDateTimeUtc();
}

bool Server_ProtocolHandler::isAuthNonceValid(const QByteArray &nonce, const QString &userName) const
{
    // secsTo is signed, so a wall-clock step backwards (NTP correction, VM resume)
    // must not make the elapsed time negative and re-validate an old nonce.
    const qint64 elapsed = authNonceCreated.secsTo(QDateTime::currentDateTimeUtc());
    return !authNonce.isEmpty() && authNonce == nonce && authNonceUser == userName && authNonceCreated.isValid() &&
           elapsed >= 0 && elapsed < kAuthNonceLifetimeSeconds;
}

void Server_ProtocolHandler::clearAuthNonce()
{
    authNonce.clear();
    authNonceUser.clear();
}

// This function must only be called from the thread this object lives in.
// Except when the server is shutting down.
// The thread must not hold any server locks when calling this (e.g. clientsLock, roomsLock).
void Server_ProtocolHandler::prepareDestroy()
{
    if (deleted) {
        return;
    }
    deleted = true;

    for (auto *room : rooms.values()) {
        room->removeClient(this);
    }

    QMap<int, QPair<int, int>> tempGames(getGames());

    server->roomsLock.lockForRead();
    QMapIterator<int, QPair<int, int>> gameIterator(tempGames);
    while (gameIterator.hasNext()) {
        gameIterator.next();

        Server_Room *room = server->getRooms().value(gameIterator.value().first);
        if (!room) {
            continue;
        }
        room->gamesLock.lockForRead();
        Server_Game *game = room->getGames().value(gameIterator.key());
        if (!game) {
            room->gamesLock.unlock();
            continue;
        }
        game->gameMutex.lock();
        auto *participant = game->getParticipants().value(gameIterator.value().second);
        if (!participant) {
            game->gameMutex.unlock();
            room->gamesLock.unlock();
            continue;
        }

        participant->disconnectClient(this);

        game->gameMutex.unlock();
        room->gamesLock.unlock();
    }
    server->roomsLock.unlock();

    server->removeClient(this);

    deleteLater();
}

void Server_ProtocolHandler::sendProtocolItem(const Response &item)
{
    ServerMessage msg;
    msg.mutable_response()->CopyFrom(item);
    msg.set_message_type(ServerMessage::RESPONSE);

    transmitProtocolItem(msg);
}

void Server_ProtocolHandler::sendProtocolItem(const SessionEvent &item)
{
    ServerMessage msg;
    msg.mutable_session_event()->CopyFrom(item);
    msg.set_message_type(ServerMessage::SESSION_EVENT);

    transmitProtocolItem(msg);
}

void Server_ProtocolHandler::sendProtocolItem(const GameEventContainer &item)
{
    ServerMessage msg;
    msg.mutable_game_event_container()->CopyFrom(item);
    msg.set_message_type(ServerMessage::GAME_EVENT_CONTAINER);

    transmitProtocolItem(msg);
}

void Server_ProtocolHandler::sendProtocolItem(const RoomEvent &item)
{
    ServerMessage msg;
    msg.mutable_room_event()->CopyFrom(item);
    msg.set_message_type(ServerMessage::ROOM_EVENT);

    transmitProtocolItem(msg);
}

Response::ResponseCode Server_ProtocolHandler::processSessionCommandContainer(const CommandContainer &cont,
                                                                              ResponseContainer &rc)
{
    const auto isPreAuthSessionCommand = [](SessionCommand::SessionCommandType type) {
        switch (type) {
            case SessionCommand::PING:
            case SessionCommand::LOGIN:
            case SessionCommand::REGISTER:
            case SessionCommand::ACTIVATE:
            case SessionCommand::FORGOT_PASSWORD_REQUEST:
            case SessionCommand::RESEND_ACTIVATION:
            case SessionCommand::FORGOT_PASSWORD_RESET:
            case SessionCommand::FORGOT_PASSWORD_CHALLENGE:
            case SessionCommand::REQUEST_PASSWORD_SALT:
            case SessionCommand::LIST_SUBMISSIONS:
            case SessionCommand::GET_SERVER_ICON:
                return true;
            default:
                return false;
        }
    };

    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.session_command_size() - 1; i >= 0; --i) {
        Response::ResponseCode resp = Response::RespInvalidCommand;
        const SessionCommand &sc = cont.session_command(i);
        const int num = getPbExtension(sc);
        if (num != SessionCommand::PING && logsDebugMessages()) { // don't log ping commands
            logDebugMessage(getSafeDebugString(sc));
        }
        const auto commandType = static_cast<SessionCommand::SessionCommandType>(num);
        if (passwordChangePending && commandType != SessionCommand::PING &&
            commandType != SessionCommand::ACCOUNT_PASSWORD) {
            resp = Response::RespFunctionNotAllowed;
        } else if (authState == NotLoggedIn && !isPreAuthSessionCommand(commandType)) {
            resp = Response::RespLoginNeeded;
        } else {
            switch (commandType) {
                case SessionCommand::PING:
                    resp = cmdPing(sc.GetExtension(Command_Ping::ext), rc);
                    break;
                case SessionCommand::LOGIN:
                    resp = cmdLogin(sc.GetExtension(Command_Login::ext), rc);
                    break;
                case SessionCommand::MESSAGE:
                    resp = cmdMessage(sc.GetExtension(Command_Message::ext), rc);
                    break;
                case SessionCommand::GET_GAMES_OF_USER:
                    resp = cmdGetGamesOfUser(sc.GetExtension(Command_GetGamesOfUser::ext), rc);
                    break;
                case SessionCommand::GET_USER_INFO:
                    resp = cmdGetUserInfo(sc.GetExtension(Command_GetUserInfo::ext), rc);
                    break;
                case SessionCommand::LIST_ROOMS:
                    resp = cmdListRooms(sc.GetExtension(Command_ListRooms::ext), rc);
                    break;
                case SessionCommand::JOIN_ROOM:
                    resp = cmdJoinRoom(sc.GetExtension(Command_JoinRoom::ext), rc);
                    break;
                case SessionCommand::LIST_USERS:
                    resp = cmdListUsers(sc.GetExtension(Command_ListUsers::ext), rc);
                    break;
                case SessionCommand::PRERELEASE_POOL_SUBMIT:
                    resp = cmdPrereleasePoolSubmit(sc.GetExtension(Command_PrereleasePoolSubmit::ext), rc);
                    break;
                case SessionCommand::PRERELEASE_POOL_GET:
                    resp = cmdPrereleasePoolGet(sc.GetExtension(Command_PrereleasePoolGet::ext), rc);
                    break;
                case SessionCommand::PRERELEASE_POOL_CLEAR:
                    resp = cmdPrereleasePoolClear(sc.GetExtension(Command_PrereleasePoolClear::ext), rc);
                    break;
                case SessionCommand::PRERELEASE_POOL_UPDATE:
                    resp = cmdPrereleasePoolUpdate(sc.GetExtension(Command_PrereleasePoolUpdate::ext), rc);
                    break;
                case SessionCommand::QUERY_CARD_SUPPORT_BATCH:
                    resp = cmdQueryCardSupportBatch(sc.GetExtension(Command_QueryCardSupportBatch::ext), rc);
                    break;
                default:
                    resp = processExtendedSessionCommand(num, sc, rc);
            }
        }
        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    return finalResponseCode;
}

bool Server_ProtocolHandler::countCommands(int weight, QList<int> &countOverTime)
{
    if (server->getCommandCountingInterval() <= 0) {
        return true;
    }
    if (countOverTime.isEmpty()) {
        countOverTime.prepend(0);
    }
    countOverTime[0] += weight;

    int totalCount = 0;
    for (int count : countOverTime) {
        totalCount += count;
    }
    const int maxCount = server->getMaxCommandCountPerInterval();
    return maxCount <= 0 || totalCount <= maxCount;
}

Response::ResponseCode Server_ProtocolHandler::processRoomCommandContainer(const CommandContainer &cont,
                                                                           ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    QReadLocker locker(&server->roomsLock);
    Server_Room *room = rooms.value(cont.room_id(), 0);
    if (!room) {
        return Response::RespNotInRoom;
    }

    resetIdleTimer();

    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.room_command_size() - 1; i >= 0; --i) {
        Response::ResponseCode resp = Response::RespInvalidCommand;
        const RoomCommand &sc = cont.room_command(i);
        const int num = getPbExtension(sc);
        if (logsDebugMessages()) {
            logDebugMessage(getSafeDebugString(sc));
        }
        // #4682: nothing runs for a room an earlier command left, and room commands are flood-counted. Their budget is
        // their own, so chatting or joining in a room never gets a player's game actions refused.
        if (!rooms.contains(cont.room_id())) {
            break;
        }
        if (!countCommands(1, roomCommandCountOverTime)) {
            finalResponseCode = Response::RespChatFlood;
            break;
        }
        switch ((RoomCommand::RoomCommandType)num) {
            case RoomCommand::LEAVE_ROOM:
                resp = cmdLeaveRoom(sc.GetExtension(Command_LeaveRoom::ext), room, rc);
                break;
            case RoomCommand::ROOM_SAY:
                resp = cmdRoomSay(sc.GetExtension(Command_RoomSay::ext), room, rc);
                break;
            case RoomCommand::ROOM_CHANNEL_SAY:
                resp = cmdRoomChannelSay(sc.GetExtension(Command_RoomChannelSay::ext), room, rc);
                break;
            case RoomCommand::CREATE_GAME:
                resp = cmdCreateGame(sc.GetExtension(Command_CreateGame::ext), room, rc);
                break;
            case RoomCommand::JOIN_GAME:
                resp = cmdJoinGame(sc.GetExtension(Command_JoinGame::ext), room, rc);
                break;
            case RoomCommand::PRERELEASE_NEXT_ROUND:
                resp = cmdPrereleaseNextRound(sc.GetExtension(Command_PrereleaseNextRound::ext), room, rc);
                break;
            case RoomCommand::PRERELEASE_SET_RESULT:
                resp = cmdPrereleaseSetResult(sc.GetExtension(Command_PrereleaseSetResult::ext), room, rc);
                break;
            case RoomCommand::PRERELEASE_TRADING_WINDOW: {
                const Command_PrereleaseTradingWindow &window = sc.GetExtension(Command_PrereleaseTradingWindow::ext);
                const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(window.event_id());
                if (authState == NotLoggedIn) {
                    resp = Response::RespLoginNeeded;
                } else if (!event) {
                    resp = Response::RespNameNotFound;
                } else {
                    resp = event->setTradingWindow(QString::fromStdString(userInfo->name()), window.open());
                }
                break;
            }
            case RoomCommand::DRAFT_START:
                resp = cmdDraftStart(sc.GetExtension(Command_DraftStart::ext), room, rc);
                break;
            case RoomCommand::DRAFT_SUBMIT_PACKS:
                resp = cmdDraftSubmitPacks(sc.GetExtension(Command_DraftSubmitPacks::ext), room, rc);
                break;
            case RoomCommand::DRAFT_PICK:
                resp = cmdDraftPick(sc.GetExtension(Command_DraftPick::ext), room, rc);
                break;
            case RoomCommand::DRAFT_STATUS:
                resp = cmdDraftStatus(sc.GetExtension(Command_DraftStatus::ext), room, rc);
                break;
        }
        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    return finalResponseCode;
}

namespace
{

/// CR 722: what the turn's controller may send for the player it controls: in-game actions only. An allowlist, so a
/// command added later is refused until it is considered. Not that player's chat, concession, draw offers or
/// acceptances, rewind votes, shortcuts or seat management (CR 722.4: no choices outside the game).
bool isTurnControllerCommand(GameCommand::GameCommandType type)
{
    switch (type) {
        case GameCommand::SHUFFLE:
        case GameCommand::MULLIGAN:
        case GameCommand::ROLL_DIE:
        case GameCommand::DRAW_CARDS:
        case GameCommand::UNDO_DRAW:
        case GameCommand::FLIP_CARD:
        case GameCommand::ATTACH_CARD:
        case GameCommand::CREATE_TOKEN:
        case GameCommand::CREATE_ARROW:
        case GameCommand::DELETE_ARROW:
        case GameCommand::SET_CARD_ATTR:
        case GameCommand::SET_CARD_COUNTER:
        case GameCommand::INC_CARD_COUNTER:
        case GameCommand::INC_COUNTER:
        case GameCommand::CREATE_COUNTER:
        case GameCommand::SET_COUNTER:
        case GameCommand::DEL_COUNTER:
        case GameCommand::NEXT_TURN:
        case GameCommand::SET_ACTIVE_PHASE:
        case GameCommand::REVEAL_CARDS:
        case GameCommand::REVEAL_RANDOM_CARDS:
        case GameCommand::MOVE_CARD:
        case GameCommand::CHANGE_ZONE_PROPERTIES:
        case GameCommand::REVERSE_TURN:
        case GameCommand::SET_DESIGNATION:
        case GameCommand::COMMANDER_PARTY:
        case GameCommand::RESOLVE_CARD:
        case GameCommand::UNDO_RESOLVE:
        case GameCommand::PROMPT_RESPONSE:
        case GameCommand::QUERY_VALID_TARGETS:
        case GameCommand::QUERY_CARD_SUPPORT:
        case GameCommand::DECLARE_ATTACKER:
        case GameCommand::DECLARE_BLOCKER:
        case GameCommand::CONFIRM_COMBAT:
        case GameCommand::ACTIVATE_ABILITY:
        case GameCommand::TAP_FOR_MANA:
        case GameCommand::UNDO_MANA:
        case GameCommand::PAY_COST:
        case GameCommand::DEAL_COMBAT_DAMAGE:
        case GameCommand::KEEP_HAND_SIZE: // the cleanup of the controlled turn waits for it (Commander)
            return true;
        default:
            return false;
    }
}

/// CR 722.4a: the controller makes no choice outside the game, so a command naming the sideboard stays refused.
bool namesSideboard(const GameCommand &command)
{
    const std::string sideboard = ZoneNames::SIDEBOARD;
    switch (static_cast<GameCommand::GameCommandType>(getPbExtension(command))) {
        case GameCommand::REVEAL_CARDS:
            return command.GetExtension(Command_RevealCards::ext).zone_name() == sideboard;
        case GameCommand::REVEAL_RANDOM_CARDS:
            return command.GetExtension(Command_RevealRandomCards::ext).zone_name() == sideboard;
        case GameCommand::MOVE_CARD: {
            const Command_MoveCard &move = command.GetExtension(Command_MoveCard::ext);
            return move.start_zone() == sideboard || move.target_zone() == sideboard;
        }
        case GameCommand::CHANGE_ZONE_PROPERTIES:
            return command.GetExtension(Command_ChangeZoneProperties::ext).zone_name() == sideboard;
        default:
            return false;
    }
}

/// CR 722: what a player whose turn is controlled may still send themselves.
bool isAllowedWhileTurnControlled(GameCommand::GameCommandType type)
{
    switch (type) {
        case GameCommand::LEAVE_GAME:
        case GameCommand::KICK_FROM_GAME:
        case GameCommand::CONCEDE:
        case GameCommand::UNCONCEDE:
        case GameCommand::GAME_SAY:
        case GameCommand::SET_PHASE_STOPS:
        case GameCommand::SET_PLAYMAT:
        case GameCommand::SET_FREEFORM_BATTLEFIELD:
        case GameCommand::SET_SIDEBOARD_PLAN:
        case GameCommand::SET_SIDEBOARD_LOCK:
        case GameCommand::SET_CARD_PRINTING:
        case GameCommand::QUERY_CARD_SUPPORT:
        case GameCommand::QUERY_VALID_TARGETS:
        case GameCommand::REWIND_VOTE:
        case GameCommand::ACCEPT_DRAW:
            return true;
        default:
            return false;
    }
}

} // namespace

Response::ResponseCode Server_ProtocolHandler::processGameCommandContainer(const CommandContainer &cont,
                                                                           ResponseContainer &rc)
{
    static QList<GameCommand::GameCommandType> antifloodCommandsWhiteList =
        QList<GameCommand::GameCommandType>()
        // draw/undo card draw (example: drawing 10 cards one by one from the deck)
        << GameCommand::DRAW_CARDS
        << GameCommand::UNDO_DRAW
        // create, delete arrows (example: targeting with 10 cards during an attack)
        << GameCommand::CREATE_ARROW
        << GameCommand::DELETE_ARROW
        // set card attributes (example: tapping 10 cards at once)
        << GameCommand::SET_CARD_ATTR
        // increment / decrement counter (example: -10 life points one by one)
        << GameCommand::INC_COUNTER
        // mulling lots of hands in a row
        << GameCommand::MULLIGAN
        // allows a user to sideboard without receiving flooding message
        << GameCommand::MOVE_CARD;

    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    // #4662: whitelisted commands are not flood-counted, so the container's size bounds how long it holds the game.
    if (cont.game_command_size() > Server_AbstractParticipant::MaxGameCommandsPerContainer) {
        return Response::RespInvalidCommand;
    }

    int roomId;
    int playerId;
    if (!getGameInfo(cont.game_id(), roomId, playerId)) {
        return Response::RespNotInRoom;
    }

    // #2325: seating test players needs the session's current admin rights too, not only those copied at join,
    // and before a command can be forwarded to another server.
    const bool sessionIsAdmin = userInfo && (userInfo->user_level() & ServerInfo_User::IsAdmin);
    for (int i = 0; i < cont.game_command_size(); ++i) {
        const auto type = static_cast<GameCommand::GameCommandType>(getPbExtension(cont.game_command(i)));
        if ((type == GameCommand::ADD_TEST_PLAYER || type == GameCommand::REMOVE_TEST_PLAYER) &&
            (!server->getAllowTestPlayers() || !sessionIsAdmin)) {
            return Response::RespFunctionNotAllowed;
        }
    }

    QReadLocker roomsLocker(&server->roomsLock);
    Server_Room *room = server->getRooms().value(roomId);
    if (!room) {
        return Response::RespNotInRoom;
    }

    QReadLocker roomGamesLocker(&room->gamesLock);
    Server_Game *game = room->getGames().value(cont.game_id());
    if (!game) {
        if (room->getExternalGames().contains(cont.game_id())) {
            if (cont.has_acting_player_id() && cont.acting_player_id() != playerId) {
                return Response::RespFunctionNotAllowed; // #2325: test players are never routed across servers
            }
            server->sendIsl_GameCommand(cont, room->getExternalGames().value(cont.game_id()).server_id(),
                                        userInfo->session_id(), roomId, playerId);
            return Response::RespNothing;
        }
        return Response::RespNotInRoom;
    }

    QMutexLocker gameLocker(&game->gameMutex);
    auto *participant = game->getParticipants().value(playerId);
    if (!participant) {
        return Response::RespNotInRoom;
    }

    // #2325: an admin acts for a test player they control. Checked on every container: the server must allow test
    // players, the session must be an admin's right now, and the seat must be a test player this session's seat
    // controls. Commands that change who sits in the game always come from the admin's own seat.
    Server_AbstractParticipant *controlledSeat =
        cont.has_acting_player_id() ? game->turn().turnControlledSeat(participant, cont.acting_player_id()) : nullptr;
    if (controlledSeat) {
        // CR 722: the turn's controller makes that player's game decisions. It cannot concede for them, speak as them
        // or manage their seat.
        for (int i = 0; i < cont.game_command_size(); ++i) {
            if (!isTurnControllerCommand(
                    static_cast<GameCommand::GameCommandType>(getPbExtension(cont.game_command(i)))) ||
                namesSideboard(cont.game_command(i))) {
                return Response::RespFunctionNotAllowed;
            }
        }
        participant = controlledSeat;
    } else if (cont.has_acting_player_id() && cont.acting_player_id() != playerId) {
        if (!server->getAllowTestPlayers() || !sessionIsAdmin) {
            return Response::RespFunctionNotAllowed;
        }
        Server_AbstractParticipant *testPlayer = game->controlledTestPlayer(participant, cont.acting_player_id());
        if (!testPlayer) {
            return Response::RespFunctionNotAllowed;
        }
        for (int i = 0; i < cont.game_command_size(); ++i) {
            if (Server_AbstractParticipant::changesSeating(cont.game_command(i))) {
                return Response::RespFunctionNotAllowed;
            }
        }
        participant = testPlayer;
    }
    // CR 722: while another player controls their turn, a player makes no game decisions of their own.
    if (!controlledSeat && !participant->isJudge() && game->turn().turnControllerOf(participant->getPlayerId()) >= 0) {
        for (int i = 0; i < cont.game_command_size(); ++i) {
            if (!isAllowedWhileTurnControlled(
                    static_cast<GameCommand::GameCommandType>(getPbExtension(cont.game_command(i))))) {
                return Response::RespFunctionNotAllowed;
            }
        }
    }

    resetIdleTimer();

    int commandCountingInterval = server->getCommandCountingInterval();
    GameEventStorage ges;
    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.game_command_size() - 1; i >= 0; --i) {
        // #4662: a seat that left (or was removed) with an earlier command runs none of the rest: its zones are gone.
        if (!participant->isSeatedInGame()) {
            break;
        }
        const GameCommand &sc = cont.game_command(i);
        if (logsDebugMessages()) {
            logDebugMessage(QString("game %1 player %2: ").arg(cont.game_id()).arg(playerId) + getSafeDebugString(sc));
        }

        if (commandCountingInterval > 0) {
            const auto counted = [](const GameCommand &command) {
                return !antifloodCommandsWhiteList.contains((GameCommand::GameCommandType)getPbExtension(command));
            };
            int weight = counted(sc) ? 1 : 0;
            if (sc.HasExtension(Command_Judge::ext)) {
                // #4681: what a judge command carries is counted like the same commands sent on their own.
                const auto &nested = sc.GetExtension(Command_Judge::ext).game_command();
                weight = qMax(1, int(std::count_if(nested.begin(), nested.end(), counted)));
            }

            if (!countCommands(weight, commandCountOverTime)) {
                // Stop here but still send what the commands already run produced: dropping
                // them would leave the clients out of sync with the server.
                finalResponseCode = Response::RespChatFlood;
                break;
            }
        }

        Response::ResponseCode resp = participant->processGameCommand(sc, rc, ges);

        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    ges.sendToGame(game);

    return finalResponseCode;
}

Response::ResponseCode Server_ProtocolHandler::processModeratorCommandContainer(const CommandContainer &cont,
                                                                                ResponseContainer &rc)
{
    if (!userInfo) {
        return Response::RespLoginNeeded;
    }
    if (!(userInfo->user_level() & ServerInfo_User::IsModerator)) {
        return Response::RespLoginNeeded;
    }

    resetIdleTimer();

    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.moderator_command_size() - 1; i >= 0; --i) {
        Response::ResponseCode resp = Response::RespInvalidCommand;
        const ModeratorCommand &sc = cont.moderator_command(i);
        const int num = getPbExtension(sc);
        if (logsDebugMessages()) {
            logDebugMessage(getSafeDebugString(sc));
        }

        resp = processExtendedModeratorCommand(num, sc, rc);
        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    return finalResponseCode;
}

Response::ResponseCode Server_ProtocolHandler::processAdminCommandContainer(const CommandContainer &cont,
                                                                            ResponseContainer &rc)
{
    if (!userInfo) {
        return Response::RespLoginNeeded;
    }
    if (!(userInfo->user_level() & ServerInfo_User::IsAdmin)) {
        return Response::RespLoginNeeded;
    }

    resetIdleTimer();

    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.admin_command_size() - 1; i >= 0; --i) {
        Response::ResponseCode resp = Response::RespInvalidCommand;
        const AdminCommand &sc = cont.admin_command(i);
        const int num = getPbExtension(sc);
        if (logsDebugMessages()) {
            logDebugMessage(getSafeDebugString(sc));
        }

        resp = processExtendedAdminCommand(num, sc, rc);
        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    return finalResponseCode;
}

Response::ResponseCode Server_ProtocolHandler::processDeveloperCommandContainer(const CommandContainer &cont,
                                                                                ResponseContainer &rc)
{
    if (!userInfo) {
        return Response::RespLoginNeeded;
    }
    if (!(userInfo->user_level() & ServerInfo_User::IsDeveloper)) {
        return Response::RespLoginNeeded;
    }

    resetIdleTimer();

    Response::ResponseCode finalResponseCode = Response::RespOk;
    for (int i = cont.developer_command_size() - 1; i >= 0; --i) {
        Response::ResponseCode resp = Response::RespInvalidCommand;
        const DeveloperCommand &sc = cont.developer_command(i);
        const int num = getPbExtension(sc);
        if (logsDebugMessages()) {
            logDebugMessage(getSafeDebugString(sc));
        }

        resp = processExtendedDeveloperCommand(num, sc, rc);
        if (resp != Response::RespOk) {
            finalResponseCode = resp;
        }
    }
    return finalResponseCode;
}

void Server_ProtocolHandler::processCommandContainer(const CommandContainer &cont)
{
    // Command processing must be disabled after prepareDestroy() has been called.
    if (deleted) {
        return;
    }

    lastDataMs = clock->elapsedMs();

    // A session that still owes a forced password change may only reach the session family,
    // where processSessionCommandContainer narrows it further to ping and the change itself.
    // Every other family is rejected here, including a container that also carries a session
    // command: the dispatch below prefers game/room over session, so testing only for the
    // absence of a session command would let such a container through.
    if (passwordChangePending &&
        (cont.game_command_size() || cont.room_command_size() || cont.moderator_command_size() ||
         cont.admin_command_size() || cont.developer_command_size())) {
        sendResponseContainer(ResponseContainer(cont.has_cmd_id() ? cont.cmd_id() : -1),
                              Response::RespFunctionNotAllowed);
        return;
    }

    ResponseContainer responseContainer(cont.has_cmd_id() ? cont.cmd_id() : -1);
    Response::ResponseCode finalResponseCode;

    if (cont.game_command_size()) {
        finalResponseCode = processGameCommandContainer(cont, responseContainer);
    } else if (cont.room_command_size()) {
        finalResponseCode = processRoomCommandContainer(cont, responseContainer);
    } else if (cont.session_command_size()) {
        finalResponseCode = processSessionCommandContainer(cont, responseContainer);
    } else if (cont.moderator_command_size()) {
        finalResponseCode = processModeratorCommandContainer(cont, responseContainer);
    } else if (cont.admin_command_size()) {
        finalResponseCode = processAdminCommandContainer(cont, responseContainer);
    } else if (cont.developer_command_size()) {
        finalResponseCode = processDeveloperCommandContainer(cont, responseContainer);
    } else {
        finalResponseCode = Response::RespInvalidCommand;
    }

    if ((finalResponseCode != Response::RespNothing)) {
        sendResponseContainer(responseContainer, finalResponseCode);
    }
}

namespace
{
/// Advances a rate-limit window by one keep-alive tick: add a fresh bucket at the front and
/// drop the oldest bucket once the window holds more than `bucketCount` of them.
void advanceCountingWindow(QList<int> &counts, int bucketCount)
{
    counts.prepend(0);
    if (counts.size() > bucketCount) {
        counts.removeLast();
    }
}
} // namespace

void Server_ProtocolHandler::pingClockTimeout()
{
    const int keepAliveInterval = server->getClientKeepAlive();
    if (keepAliveInterval > 0) {
        const int messageCountingInterval = server->getMessageCountingInterval();
        if (messageCountingInterval > 0) {
            const int messageBucketCount = messageCountingInterval / keepAliveInterval;
            advanceCountingWindow(messageSizeOverTime, messageBucketCount);
            advanceCountingWindow(messageCountOverTime, messageBucketCount);
        }

        const int commandCountingInterval = server->getCommandCountingInterval();
        if (commandCountingInterval > 0) {
            advanceCountingWindow(commandCountOverTime, commandCountingInterval / keepAliveInterval);
            advanceCountingWindow(roomCommandCountOverTime, commandCountingInterval / keepAliveInterval);
        }
    }

    const qint64 nowMs = clock->elapsedMs();
    const qint64 secondsSinceData = (nowMs - lastDataMs) / 1000;
    if (secondsSinceData > server->getMaxPlayerInactivityTime()) {
        qWarning().noquote() << "Ending session for inactivity" << "| user"
                             << (userInfo ? QString::fromStdString(userInfo->name())
                                          : QStringLiteral("<not logged in>"))
                             << "| address" << getAddress() << "| connection" << getConnectionType()
                             << "| seconds since data" << secondsSinceData << "| limit"
                             << server->getMaxPlayerInactivityTime() << "| keepalive interval"
                             << server->getClientKeepAlive() << "s";
        prepareDestroy();
    }

    // PrivLevel users, Moderators, Admins, and Developers are not subject to the server idle timeout policy.
    const bool hasPrivLevel = userInfo && QString::fromStdString(userInfo->privlevel()).toLower() != "none";
    const bool isStaff =
        userInfo && (userInfo->user_level() &
                     (ServerInfo_User::IsModerator | ServerInfo_User::IsAdmin | ServerInfo_User::IsDeveloper));
    const bool isExemptFromIdleTimeout = hasPrivLevel || isStaff;
    if (!isExemptFromIdleTimeout) {
        const int idleTimeout = server->getIdleClientTimeout();
        const qint64 idleDuration = (nowMs - lastActionMs) / 1000;

        if (idleTimeout > 0 && idleClientWarningSent && idleDuration > idleTimeout) {
            qWarning().noquote() << "Ending session for idleness" << "| user"
                                 << (userInfo ? QString::fromStdString(userInfo->name())
                                              : QStringLiteral("<not logged in>"))
                                 << "| address" << getAddress() << "| connection" << getConnectionType()
                                 << "| seconds since action" << idleDuration << "| limit" << idleTimeout
                                 << "| keepalive interval" << server->getClientKeepAlive() << "s";
            prepareDestroy();
        }

        const bool shouldWarnBeforeIdleTimeout =
            idleTimeout > 0 && !idleClientWarningSent && idleDuration >= qCeil(idleTimeout * .9);
        if (shouldWarnBeforeIdleTimeout) {
            Event_NotifyUser event;
            event.set_type(Event_NotifyUser::IDLEWARNING);
            SessionEvent *se = prepareSessionEvent(event);
            sendProtocolItem(*se);
            delete se;
            idleClientWarningSent = true;
        }
    }
}

Response::ResponseCode Server_ProtocolHandler::cmdPing(const Command_Ping & /*cmd*/, ResponseContainer & /*rc*/)
{
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdLogin(const Command_Login &cmd, ResponseContainer &rc)
{
    QString userName = nameFromStdString(cmd.user_name()).simplified();
    QString clientId = nameFromStdString(cmd.clientid()).simplified();
    QString clientVersion = nameFromStdString(cmd.clientver()).simplified();
    QString password;
    bool needsHash = false;
    if (cmd.has_password()) {
        if (cmd.password().length() > MAX_NAME_LENGTH) {
            return Response::RespWrongPassword;
        }
        password = QString::fromStdString(cmd.password());
        needsHash = true;
    } else if (cmd.hashed_password().length() > MAX_NAME_LENGTH) {
        return Response::RespContextError;
    } else {
        password = nameFromStdString(cmd.hashed_password());
    }

    if (userInfo != 0) {
        return Response::RespContextError;
    }

    // In strict mode only challenge-response logins are accepted, but only for
    // registered SQL accounts: guests (no DB row) and non-SQL authentication
    // methods have no stored verifier to challenge against. userExists is false
    // for both (it requires AuthenticationSql), so a single check covers them.
    const bool isRegisteredAccount = databaseInterface != nullptr && databaseInterface->userExists(userName);
    if (server->requiresChallengeResponseAuth() && isRegisteredAccount &&
        (!cmd.has_hashed_password() || cmd.hashed_password().rfind("$challenge$", 0) != 0)) {
        auto *re = new Response_Login;
        re->set_denied_reason_str("Client upgrade required");
        re->add_missing_features("challenge_response_auth");
        rc.setResponseExtension(re);
        return Response::RespClientUpdateRequired;
    }

    // check client feature set against server feature set
    FeatureSet features;
    QMap<QString, bool> receivedClientFeatures;
    QMap<QString, bool> missingClientFeatures;

    int featureCount = qMin(cmd.clientfeatures().size(), MAX_NAME_LENGTH);
    for (int i = 0; i < featureCount; ++i) {
        receivedClientFeatures.insert(nameFromStdString(cmd.clientfeatures(i)).simplified(), false);
    }
    advertisedClientFeatures.clear();
    for (auto it = receivedClientFeatures.constBegin(); it != receivedClientFeatures.constEnd(); ++it) {
        advertisedClientFeatures.insert(it.key());
    }

    missingClientFeatures =
        features.identifyMissingFeatures(receivedClientFeatures, server->getServerRequiredFeatureList());

    if (!missingClientFeatures.isEmpty()) {
        if (features.isRequiredFeaturesMissing(missingClientFeatures, server->getServerRequiredFeatureList())) {
            auto *re = new Response_Login;
            re->set_denied_reason_str("Client upgrade required");
            QMap<QString, bool>::iterator i;
            for (i = missingClientFeatures.begin(); i != missingClientFeatures.end(); ++i) {
                re->add_missing_features(i.key().toStdString().c_str());
            }
            rc.setResponseExtension(re);
            return Response::RespClientUpdateRequired;
        }
    }

    QString reasonStr;
    int banSecondsLeft = 0;
    QString connectionType = getConnectionType();
    // Throttle before doing any work: a locked-out address must not get a full
    // database round trip and password verification on every attempt.
    if (server->isLoginRateLimited(getAddress(), userName)) {
        int remaining = server->loginRateLimitRemainingSeconds(getAddress(), userName);
        if (remaining > 0) {
            auto *re = new Response_Login;
            re->set_denied_end_time(QDateTime::currentDateTime().addSecs(remaining).toSecsSinceEpoch());
            rc.setResponseExtension(re);
        }
        return Response::RespTooManyRequests;
    }
    AuthenticationResult res = server->loginUser(this, userName, password, needsHash, reasonStr, banSecondsLeft,
                                                 clientId, clientVersion, connectionType);
    switch (res) {
        case UserIsBanned: {
            auto *re = new Response_Login;
            re->set_denied_reason_str(reasonStr.toStdString());
            if (banSecondsLeft != 0) {
                re->set_denied_end_time(QDateTime::currentDateTime().addSecs(banSecondsLeft).toSecsSinceEpoch());
            }
            rc.setResponseExtension(re);
            return Response::RespUserIsBanned;
        }
        case NotLoggedIn:
            if (server->recordFailedLogin(getAddress(), userName)) {
                int remaining = server->loginRateLimitRemainingSeconds(getAddress(), userName);
                if (remaining > 0) {
                    auto *re = new Response_Login;
                    re->set_denied_end_time(QDateTime::currentDateTime().addSecs(remaining).toSecsSinceEpoch());
                    rc.setResponseExtension(re);
                }
                return Response::RespTooManyRequests;
            }
            return Response::RespWrongPassword;
        case WouldOverwriteOldSession:
            return Response::RespWouldOverwriteOldSession;
        case UsernameInvalid: {
            server->recordFailedLogin(getAddress(), userName);
            auto *re = new Response_Login;
            re->set_denied_reason_str(reasonStr.toStdString());
            rc.setResponseExtension(re);
            return Response::RespUsernameInvalid;
        }
        case RegistrationRequired:
            return Response::RespRegistrationRequired;
        case ClientIdRequired:
            return Response::RespClientIdRequired;
        case UserIsInactive:
            server->recordFailedLogin(getAddress(), userName);
            return Response::RespAccountNotActivated;
        case UserIsDisabled:
            return Response::RespAccountDisabled;
        case PasswordChangeRequired:
            // The credentials were right, but the account must choose a new password first.
            // Keep the session authenticated just far enough for the client to do that:
            // processCommandContainer refuses everything except the change itself.
            authState = PasswordRight;
            passwordChangePending = true;
            return Response::RespPasswordChangeRequired;
        default:
            server->clearFailedLogins(getAddress(), userName);
            authState = res;
            usingRealPassword = needsHash;
    }

    // limit the number of non-privileged users that can connect to the server based on configuration settings
    if (!userInfo || QString::fromStdString(userInfo->privlevel()).toLower() == "none") {
        if (server->getMaxUserLimitEnabled()) {
            if (server->getUsersCount() > server->getMaxUserTotal()) {
                qDebug() << "Max Users Total Limit Reached, please increase the max_users_total setting.";
                return Response::RespServerFull;
            }
        }
    }

    userName = QString::fromStdString(userInfo->name());
    Event_ServerMessage event;
    event.set_message(server->getLoginMessage().toStdString());
    rc.enqueuePostResponseItem(ServerMessage::SESSION_EVENT, prepareSessionEvent(event));

    SessionEvent *loginEvent = server->getLoginSessionEvent();
    if (loginEvent) {
        rc.enqueuePostResponseItem(ServerMessage::SESSION_EVENT, loginEvent);
    }

    auto *re = new Response_Login;
    re->mutable_user_info()->CopyFrom(copyUserInfo(true));

    if (authState == PasswordRight) {
        QMapIterator<QString, ServerInfo_User> buddyIterator(databaseInterface->getBuddyList(userName));
        while (buddyIterator.hasNext()) {
            re->add_buddy_list()->CopyFrom(buddyIterator.next().value());
        }

        QMapIterator<QString, ServerInfo_User> ignoreIterator(databaseInterface->getIgnoreList(userName));
        while (ignoreIterator.hasNext()) {
            re->add_ignore_list()->CopyFrom(ignoreIterator.next().value());
        }
    }

    // return to client any missing features the server has that the client does not
    if (!missingClientFeatures.isEmpty()) {
        QMap<QString, bool>::iterator i;
        for (i = missingClientFeatures.begin(); i != missingClientFeatures.end(); ++i) {
            re->add_missing_features(i.key().toStdString().c_str());
        }
    }

    joinPersistentGames(rc);
    databaseInterface->removeForgotPassword(userName);
    onLogin(rc);
    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdMessage(const Command_Message &cmd, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    QReadLocker locker(&server->clientsLock);

    QString receiver = nameFromStdString(cmd.user_name());
    Server_AbstractUserInterface *userInterface = server->findUser(receiver);
    if (!userInterface) {
        return Response::RespNameNotFound;
    }
    if (databaseInterface->isInIgnoreList(receiver, QString::fromStdString(userInfo->name()))) {
        return Response::RespInIgnoreList;
    }
    if (!addSaidMessageSize(static_cast<int>(cmd.message().size()))) {
        return Response::RespChatFlood;
    }

    Event_UserMessage event;
    event.set_sender_name(userInfo->name());
    event.set_receiver_name(receiver.toStdString());
    event.set_message(textFromStdString(cmd.message()).toStdString()); // #4682

    SessionEvent *se = prepareSessionEvent(event);
    userInterface->sendProtocolItem(*se);
    rc.enqueuePreResponseItem(ServerMessage::SESSION_EVENT, se);

    databaseInterface->logMessage(
        userInfo->id(), QString::fromStdString(userInfo->name()), QString::fromStdString(userInfo->address()),
        textFromStdString(cmd.message()), Server_DatabaseInterface::MessageTargetChat,
        // A federated user's id belongs to the remote server's
        // database, not ours. Logging it would collide with a
        // local id and corrupt local history lookups.
        userInterface->getUserInfo()->server_id() == -1 ? userInterface->getUserInfo()->id() : 0, receiver);
    resetIdleTimer();
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdGetGamesOfUser(const Command_GetGamesOfUser &cmd,
                                                                 ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    // Do not show games to someone on the ignore list of that user, except for mods
    QString target_user = nameFromStdString(cmd.user_name());
    {
        // findUser may only be called with clientsLock held.
        QReadLocker locker(&server->clientsLock);
        if (!server->findUser(target_user)) {
            return Response::RespNameNotFound;
        }
    }
    if (!(userInfo->user_level() & (ServerInfo_User::IsModerator | ServerInfo_User::IsAdmin)) &&
        databaseInterface->isInIgnoreList(target_user, QString::fromStdString(userInfo->name()))) {
        return Response::RespInIgnoreList;
    }

    // We don't need to check whether the user is logged in; persistent games should also work.
    // The client needs to deal with an empty result list.

    auto *re = new Response_GetGamesOfUser;
    server->roomsLock.lockForRead();
    QMapIterator<int, Server_Room *> roomIterator(server->getRooms());
    while (roomIterator.hasNext()) {
        Server_Room *room = roomIterator.next().value();
        room->gamesLock.lockForRead();
        room->getInfo(*re->add_room_list(), false, true, true, userInfo);
        QListIterator<ServerInfo_Game> gameIterator(room->getGamesOfUser(nameFromStdString(cmd.user_name())));
        while (gameIterator.hasNext()) {
            re->add_game_list()->CopyFrom(gameIterator.next());
        }
        room->gamesLock.unlock();
    }
    server->roomsLock.unlock();

    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdGetUserInfo(const Command_GetUserInfo &cmd, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    QString userName = nameFromStdString(cmd.user_name());
    auto *re = new Response_GetUserInfo;
    if (userName.isEmpty()) {
        re->mutable_user_info()->CopyFrom(*userInfo);
    } else {

        QReadLocker locker(&server->clientsLock);

        ServerInfo_User_Container *infoSource = server->findUser(userName);
        if (!infoSource) {
            re->mutable_user_info()->CopyFrom(databaseInterface->getUserData(userName, true));
            // The user is not currently online. Mirror the redaction that
            // copyUserInfo() applies to online users: the id and email address
            // are only ever visible to the account owner, and the client id
            // only to moderators.
            re->mutable_user_info()->clear_id();
            re->mutable_user_info()->clear_email();
            if (!(userInfo->user_level() & ServerInfo_User::IsModerator)) {
                re->mutable_user_info()->clear_clientid();
            }
        } else {
            re->mutable_user_info()->CopyFrom(
                infoSource->copyUserInfo(true, false, userInfo->user_level() & ServerInfo_User::IsModerator));
        }
    }

    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdListRooms(const Command_ListRooms & /*cmd*/, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    Event_ListRooms event;
    QReadLocker roomsLocker(&server->roomsLock);
    QMapIterator<int, Server_Room *> roomIterator(server->getRooms());
    while (roomIterator.hasNext()) {
        roomIterator.next().value()->getInfo(*event.add_room_list(), false, false, true, userInfo);
    }
    rc.enqueuePreResponseItem(ServerMessage::SESSION_EVENT, prepareSessionEvent(event));

    acceptsRoomListChanges = true;
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdJoinRoom(const Command_JoinRoom &cmd, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    if (rooms.contains(cmd.room_id())) {
        return Response::RespContextError;
    }

    QReadLocker serverLocker(&server->roomsLock);
    Server_Room *room = server->getRooms().value(cmd.room_id(), 0);
    if (!room) {
        return Response::RespNameNotFound;
    }

    if (!(userInfo->user_level() & ServerInfo_User::IsModerator)) {
        if (!(room->userMayJoin(*userInfo))) {
            return Response::RespUserLevelTooLow;
        }
    }

    room->addClient(this);
    rooms.insert(room->getId(), room);

    QReadLocker chatHistoryLocker(&room->historyLock);
    const QList<ServerInfo_ChatMessage> mainChatHistory = room->getChatHistory(Server_Room::MAIN_CHANNEL_KEY);
    for (const ServerInfo_ChatMessage &chatMessage : mainChatHistory) {
        Event_RoomSay roomChatHistory;
        roomChatHistory.set_message(chatMessage.sender_name() + ": " + chatMessage.message());
        roomChatHistory.set_message_type(Event_RoomSay::ChatHistory);
        roomChatHistory.set_time_of(
            QDateTime::fromString(QString::fromStdString(chatMessage.time())).toMSecsSinceEpoch());
        rc.enqueuePostResponseItem(ServerMessage::ROOM_EVENT, room->prepareRoomEvent(roomChatHistory));
    }

    // Replay the history of every catalog channel the joining user may see.
    // Public channels are replayed to everyone; restricted channels only to
    // members whose privilege level meets the channel's access level.
    for (const ServerInfo_RoomChannel &channel : room->getChannels()) {
        if (!room->mayReadChannel(*userInfo, channel)) {
            continue;
        }
        const QList<ServerInfo_ChatMessage> channelHistory = room->getChatHistory(QString::fromStdString(channel.id()));
        for (const ServerInfo_ChatMessage &chatMessage : channelHistory) {
            Event_RoomChannelSay channelChatHistory;
            channelChatHistory.set_channel_id(channel.id());
            channelChatHistory.set_message(chatMessage.sender_name() + ": " + chatMessage.message());
            channelChatHistory.set_time_of(
                QDateTime::fromString(QString::fromStdString(chatMessage.time())).toMSecsSinceEpoch());
            rc.enqueuePostResponseItem(ServerMessage::ROOM_EVENT, room->prepareRoomEvent(channelChatHistory));
        }
    }

    Event_RoomSay joinMessageEvent;
    joinMessageEvent.set_message(room->getJoinMessage().toStdString());
    joinMessageEvent.set_message_type(Event_RoomSay::Welcome);
    rc.enqueuePostResponseItem(ServerMessage::ROOM_EVENT, room->prepareRoomEvent(joinMessageEvent));

    auto *re = new Response_JoinRoom;
    room->getInfo(*re->mutable_room_info(), true, false, true, userInfo);

    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdListUsers(const Command_ListUsers & /*cmd*/, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    auto *re = new Response_ListUsers;
    server->clientsLock.lockForRead();
    QMapIterator<QString, Server_ProtocolHandler *> userIterator = server->getUsers();
    while (userIterator.hasNext()) {
        re->add_user_list()->CopyFrom(userIterator.next().value()->copyUserInfo(false));
    }
    QMapIterator<QString, Server_AbstractUserInterface *> extIterator = server->getExternalUsers();
    while (extIterator.hasNext()) {
        re->add_user_list()->CopyFrom(extIterator.next().value()->copyUserInfo(false));
    }

    acceptsUserListChanges = true;
    server->clientsLock.unlock();

    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode
Server_ProtocolHandler::cmdLeaveRoom(const Command_LeaveRoom & /*cmd*/, Server_Room *room, ResponseContainer & /*rc*/)
{
    rooms.remove(room->getId());
    room->removeClient(this);
    return Response::RespOk;
}

bool Server_ProtocolHandler::addSaidMessageSize(int size)
{
    if (server->getMessageCountingInterval() <= 0) {
        return true;
    }

    int totalSize = 0, totalCount = 0;
    if (messageSizeOverTime.isEmpty()) {
        messageSizeOverTime.prepend(0);
    }

    messageSizeOverTime[0] += size;
    for (int messageSize : messageSizeOverTime) {
        totalSize += messageSize;
    }

    if (messageCountOverTime.isEmpty()) {
        messageCountOverTime.prepend(0);
    }

    messageCountOverTime[0] += 1;
    for (int messageCount : messageCountOverTime) {
        totalCount += messageCount;
    }

    return totalSize <= server->getMaxMessageSizePerInterval() && totalCount <= server->getMaxMessageCountPerInterval();
}

Response::ResponseCode
Server_ProtocolHandler::cmdRoomSay(const Command_RoomSay &cmd, Server_Room *room, ResponseContainer & /*rc*/)
{
    if (!addSaidMessageSize(static_cast<int>(cmd.message().size()))) {
        return Response::RespChatFlood;
    }
    QString msg = textFromStdString(cmd.message()); // #4682: capped even with message counting off

    msg.replace(QChar('\n'), QChar(' '));

    room->say(QString::fromStdString(userInfo->name()), msg);

    databaseInterface->logMessage(userInfo->id(), QString::fromStdString(userInfo->name()),
                                  QString::fromStdString(userInfo->address()), msg,
                                  Server_DatabaseInterface::MessageTargetRoom, room->getId(), room->getName());

    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdRoomChannelSay(const Command_RoomChannelSay &cmd,
                                                                 Server_Room *room,
                                                                 ResponseContainer & /*rc*/)
{
    const QString channelId = QString::fromStdString(cmd.channel_id());
    const ServerInfo_RoomChannel *channel = room->findChannel(channelId);
    if (channel == nullptr) {
        // The client only ever offers catalog ids; a crafted or stale id is rejected.
        return Response::RespInvalidCommand;
    }
    if (!room->mayWriteChannel(*userInfo, *channel)) {
        return Response::RespFunctionNotAllowed;
    }

    if (!addSaidMessageSize(static_cast<int>(cmd.message().size()))) {
        return Response::RespChatFlood;
    }
    QString msg = textFromStdString(cmd.message()); // #4682: capped even with message counting off

    msg.replace(QChar('\n'), QChar(' '));

    room->say(QString::fromStdString(userInfo->name()), msg, channelId);

    databaseInterface->logMessage(
        userInfo->id(), QString::fromStdString(userInfo->name()), QString::fromStdString(userInfo->address()), msg,
        Server_DatabaseInterface::MessageTargetRoomChannel, room->getId(), room->getName(), channelId);

    return Response::RespOk;
}

Response::ResponseCode
Server_ProtocolHandler::cmdCreateGame(const Command_CreateGame &cmd, Server_Room *room, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    if (cmd.password().length() > MAX_NAME_LENGTH) {
        return Response::RespContextError;
    }

    auto level = userInfo->user_level();
    bool isJudge = level & ServerInfo_User::IsJudge;
    int maxGames = server->getMaxGamesPerUser();
    bool asJudge = cmd.join_as_judge();
    bool asSpectator = cmd.join_as_spectator();
    // allow judges to open games as spectator without limit to facilitate bots etc, -1 means no limit
    if (!(isJudge && asJudge && asSpectator) && maxGames >= 0 &&
        room->getGamesCreatedByUser(QString::fromStdString(userInfo->name())) >= maxGames) {
        return Response::RespContextError;
    }

    // if a non judge user tries to create a game as judge while not permitted, instead create a normal game
    if (asJudge && !(server->permitCreateGameAsJudge() || isJudge)) {
        asJudge = false;
    }

    QList<int> gameTypes;
    int gameTypeCount = qMin(cmd.game_type_ids().size(), MAX_NAME_LENGTH);
    for (int i = 0; i < gameTypeCount; ++i) { // the client actually only sends one of these
        // Stored as an int and later used to index the room's game-type list (replays).
        const int gameTypeId = static_cast<int>(cmd.game_type_ids(i));
        if (gameTypeId < 0 || gameTypeId >= room->getGameTypes().size()) {
            return Response::RespInvalidCommand;
        }
        gameTypes.append(gameTypeId);
    }

    QString description = nameFromStdString(cmd.description());
    const bool draftEvent = cmd.has_draft_event() && cmd.draft_event();
    // A regular draft event also sends prerelease_event: its lobby pairs Swiss rounds like a prerelease event.
    const bool prereleaseEvent = cmd.has_prerelease_event() && cmd.prerelease_event();
    // A sealed Commander event is a prerelease event: its lobby is still no Commander game, its pods are.
    const bool sealedCommander = prereleaseEvent && !draftEvent && cmd.has_sealed_commander() && cmd.sealed_commander();
    const int eventRounds =
        prereleaseEvent ? qBound(1, cmd.has_event_rounds() ? static_cast<int>(cmd.event_rounds()) : 3, 10) : 3;
    const int eventPodSize =
        sealedCommander ? qBound(2, cmd.has_event_pod_size() ? static_cast<int>(cmd.event_pod_size()) : 4, 4) : 2;
    const int eventRoundMinutes =
        prereleaseEvent
            ? qBound(1, cmd.has_event_round_minutes() ? static_cast<int>(cmd.event_round_minutes()) : 50, 600)
            : 50;
    // A resume code reopens a saved event; otherwise the event gets a fresh one.
    QString eventCode;
    if (prereleaseEvent) {
        const QString asked = cmd.has_event_resume_code()
                                  ? QString::fromStdString(cmd.event_resume_code()).trimmed().toUpper()
                                  : QString();
        if (!asked.isEmpty()) {
            // Resuming a code a live lobby still uses would fork one event record between two events.
            if (server->getPrereleasePools().codeInUse(asked)) {
                return Response::RespContextError;
            }
            // The resume code is public (it is in the game list): only the saved host may
            // reopen the event, since a resumed lobby can read every player's pool.
            const Server_PrereleaseStore::SavedEvent saved = server->getPrereleaseStore().get(asked);
            if (!saved.code.isEmpty() &&
                QString::compare(saved.host, QString::fromStdString(userInfo->name()), Qt::CaseInsensitive) != 0) {
                return Response::RespContextError;
            }
            eventCode = asked;
        } else {
            do {
                eventCode = Server_PrereleaseStore::generateCode();
            } while (server->getPrereleasePools().codeInUse(eventCode));
        }
    }
    // The Commander limited preset carries the event's deck construction rules.
    CommanderLimitedConfig commanderLimited;
    if (sealedCommander) {
        commanderLimited.maxCommanders = 2; // a partner pair is legal whenever both cards are
        switch (cmd.commander_preset()) {
            case COMMANDER_SEALED_60:
            case COMMANDER_DRAFT_60:
                commanderLimited.deckSize = 60;
                commanderLimited.singleton = false;
                commanderLimited.deckSizeIsMinimum = true;
                break;
            case COMMANDER_BOX_LEAGUE:
                commanderLimited.deckSize = 60;
                commanderLimited.singleton = false;
                commanderLimited.deckSizeIsMinimum = true;
                commanderLimited.ignoreColorIdentity = true;
                break;
            case COMMANDER_SEALED_100:
            case COMMANDER_SEALED_COMMUNITY_100:
            case COMMANDER_LIMITED_CUSTOM:
            default:
                break; // 100 cards, singleton
        }
    }
    bool commanderRules = !prereleaseEvent && cmd.has_commander_rules() && cmd.commander_rules();
    if (commanderRules && !hasClientFeature(COMMANDER_RULES_CLIENT_FEATURE)) {
        return refuseCommanderRulesClient(rc);
    }
    const bool automateCardEffects = cmd.has_automate_card_effects() && cmd.automate_card_effects();
    if (automateCardEffects && !server->getCardScriptLibrary()) {
        return Response::RespFunctionNotAllowed; // never silently create a manual game instead
    }
    const QString commanderPartyRuleset = QString::fromStdString(cmd.commander_party_ruleset());
    if (!commanderPartyRuleset.isEmpty()) {
        // Commander Party layers onto Commander rules; an unknown id is refused, never ignored.
        if (!commanderRules || rules::party::findRuleset(commanderPartyRuleset) == nullptr) {
            return Response::RespInvalidCommand;
        }
    }
    // A draft event is not Commander by itself: Draft Commander sends Commander rules and 40 life, a regular
    // draft does not (Dan 2026-12-19: group Commander draft with sealed, keep regular draft separate).
    int startingLifeTotal =
        prereleaseEvent ? 20 : (cmd.has_starting_life_total() ? cmd.starting_life_total() : (commanderRules ? 40 : 20));
    int maxPlayers = static_cast<int>(cmd.max_players());
    if (draftEvent && !prereleaseEvent) {
        // One Draft Commander pod.
        maxPlayers = qBound(2, maxPlayers > 0 ? maxPlayers : Server_Draft::kMaxSeats, Server_Draft::kMaxSeats);
    } else if (prereleaseEvent) {
        // A regular draft event runs pods of up to eight in the event lobby.
        maxPlayers = Server_PrereleaseEvent::kMaxPlayers;
    } else if (maxPlayers < 1 || maxPlayers > Server_Game::kMaxPlayers) {
        return Response::RespContextError; // #4682
    }

    bool shareDecklistsOnLoad = cmd.has_share_decklists_on_load() ? cmd.share_decklists_on_load() : false;
    bool shufflePlayers = cmd.has_shuffle_players() ? cmd.shuffle_players() : false;

    const int gameId = databaseInterface->getNextGameId();
    if (gameId == -1) {
        return Response::RespInternalError;
    }

    // When server doesn't permit registered users to exist, do not honor only-reg setting
    bool onlyRegisteredUsers = cmd.only_registered() && (server->permitUnregisteredUsers());
    GameConfig config{.creatorInfo = copyUserInfo(false),
                      .gameId = gameId,
                      .description = description,
                      .password = QString::fromStdString(cmd.password()),
                      .maxPlayers = maxPlayers,
                      .gameTypes = gameTypes,
                      .onlyBuddies = cmd.only_buddies(),
                      .onlyRegistered = onlyRegisteredUsers,
                      .spectatorsAllowed = prereleaseEvent || cmd.spectators_allowed(),
                      .spectatorsNeedPassword = cmd.spectators_need_password(),
                      .spectatorsCanTalk = cmd.spectators_can_talk(),
                      .spectatorsSeeEverything = cmd.spectators_see_everything(),
                      .startingLifeTotal = startingLifeTotal,
                      .shareDecklistsOnLoad = shareDecklistsOnLoad,
                      .shufflePlayers = shufflePlayers,
                      .commanderRules = commanderRules,
                      .automateCardEffects = automateCardEffects,
                      .prereleaseEvent = prereleaseEvent,
                      .draftEvent = draftEvent,
                      .sealedCommander = sealedCommander,
                      .prereleaseRounds = eventRounds,
                      .prereleasePodSize = eventPodSize,
                      .prereleaseRoundMinutes = eventRoundMinutes,
                      .prereleaseCode = eventCode,
                      .commanderLimited = commanderLimited,
                      .commanderPartyRuleset = commanderPartyRuleset};

    auto *game = new Server_Game(config, room);

    GameRoleInfo roleInfo{.isJudge = asJudge, .isSpectator = asSpectator};
    game->addPlayer(this, rc, roleInfo, false);
    room->addGame(game);
    if (prereleaseEvent) {
        room->addPrereleaseEvent(gameId, QString::fromStdString(userInfo->name()), sealedCommander, eventRounds,
                                 eventPodSize, eventRoundMinutes, eventCode, commanderLimited);
    }
    if (draftEvent) {
        room->addDraftEvent(gameId, QString::fromStdString(userInfo->name()));
    }

    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdPrereleaseNextRound(const Command_PrereleaseNextRound &cmd,
                                                                      Server_Room *room,
                                                                      ResponseContainer & /*rc*/)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(cmd.event_id());
    if (!event) {
        return Response::RespNameNotFound;
    }
    // A regular draft event pairs its rounds only once the draft is over.
    if (const QSharedPointer<Server_DraftEvent> draft = room->getDraftEvent(cmd.event_id());
        draft && !draft->complete()) {
        return Response::RespContextError;
    }
    return event->startNextRound(QString::fromStdString(userInfo->name()));
}

Response::ResponseCode Server_ProtocolHandler::cmdPrereleaseSetResult(const Command_PrereleaseSetResult &cmd,
                                                                      Server_Room *room,
                                                                      ResponseContainer & /*rc*/)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    const QSharedPointer<Server_PrereleaseEvent> event = room->getPrereleaseEvent(cmd.event_id());
    if (!event) {
        return Response::RespNameNotFound;
    }
    QStringList winners;
    for (const std::string &winner : cmd.winners()) {
        winners.append(QString::fromStdString(winner));
    }
    return event->setResult(QString::fromStdString(userInfo->name()), static_cast<int>(cmd.round()),
                            static_cast<int>(cmd.table()), static_cast<int>(cmd.wins_a()),
                            static_cast<int>(cmd.wins_b()), static_cast<int>(cmd.draws()), cmd.agreed_draw(), winners);
}

namespace
{
/** Fills the draft response's status and message and returns the matching response code. */
Response::ResponseCode fillDraftStatus(Response_Draft *re, Response_Draft::Status status)
{
    re->set_status(status);
    switch (status) {
        case Response_Draft::OK:
            return Response::RespOk;
        case Response_Draft::NO_SUCH_EVENT:
            re->set_message("There is no draft with that game id.");
            return Response::RespNameNotFound;
        case Response_Draft::NOT_HOST:
            re->set_message("Only the draft's host can do that.");
            return Response::RespFunctionNotAllowed;
        case Response_Draft::NOT_SEATED:
            re->set_message("You are not seated in this draft.");
            return Response::RespFunctionNotAllowed;
        case Response_Draft::ALREADY_STARTED:
            re->set_message("The draft has already started.");
            return Response::RespContextError;
        case Response_Draft::NOT_STARTED:
            re->set_message("The host has not started the draft yet.");
            return Response::RespContextError;
        case Response_Draft::ALREADY_SUBMITTED:
            re->set_message("You already submitted your packs.");
            return Response::RespContextError;
        case Response_Draft::BAD_PACKS:
            re->set_message("The packs were refused: they must be complete, one copy per card and the same size "
                            "for every player.");
            return Response::RespContextError;
        case Response_Draft::ALREADY_PICKED:
            re->set_message("You already picked in this pack; wait for the others.");
            return Response::RespContextError;
        case Response_Draft::BAD_INDEX:
            re->set_message("There is no card with that index in your pack.");
            return Response::RespContextError;
        case Response_Draft::WRONG_PHASE:
            re->set_message("The draft is over.");
            return Response::RespContextError;
        case Response_Draft::BAD_SET:
            re->set_message("Pick a set to draft from.");
            return Response::RespContextError;
        case Response_Draft::BAD_PLAYERS:
            re->set_message("A draft pod needs two to eight seated players.");
            return Response::RespContextError;
    }
    return Response::RespInternalError;
}

/** Sets the draft response and returns its response code. */
Response::ResponseCode answerDraft(ResponseContainer &rc, Response_Draft *re, Response_Draft::Status status)
{
    const Response::ResponseCode code = fillDraftStatus(re, status);
    rc.setResponseExtension(re);
    return code;
}
} // namespace

Response::ResponseCode
Server_ProtocolHandler::cmdDraftStart(const Command_DraftStart &cmd, Server_Room *room, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    auto *re = new Response_Draft;
    re->set_game_id(cmd.game_id());
    const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(cmd.game_id());
    const QList<PrereleasePoolCard> cube(cmd.cube().begin(), cmd.cube().end());
    const Response_Draft::Status status =
        event ? event->start(QString::fromStdString(userInfo->name()), QString::fromStdString(cmd.set_code()),
                             static_cast<int>(cmd.packs()), static_cast<int>(cmd.pick_seconds()), cube,
                             static_cast<int>(cmd.pack_size()), *re)
              : Response_Draft::NO_SUCH_EVENT;
    return answerDraft(rc, re, status);
}

Response::ResponseCode Server_ProtocolHandler::cmdDraftSubmitPacks(const Command_DraftSubmitPacks &cmd,
                                                                   Server_Room *room,
                                                                   ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    auto *re = new Response_Draft;
    re->set_game_id(cmd.game_id());
    QList<QList<PrereleasePoolCard>> packs;
    for (const DraftPack &pack : cmd.pack()) {
        packs.append(QList<PrereleasePoolCard>(pack.card().begin(), pack.card().end()));
    }
    const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(cmd.game_id());
    const Response_Draft::Status status = event
                                              ? event->submitPacks(QString::fromStdString(userInfo->name()), packs, *re)
                                              : Response_Draft::NO_SUCH_EVENT;
    return answerDraft(rc, re, status);
}

Response::ResponseCode
Server_ProtocolHandler::cmdDraftPick(const Command_DraftPick &cmd, Server_Room *room, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    auto *re = new Response_Draft;
    re->set_game_id(cmd.game_id());
    const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(cmd.game_id());
    const Response_Draft::Status status =
        event ? event->pick(QString::fromStdString(userInfo->name()), QString::fromStdString(cmd.player_name()),
                            static_cast<int>(cmd.card_index()), *re)
              : Response_Draft::NO_SUCH_EVENT;
    return answerDraft(rc, re, status);
}

Response::ResponseCode
Server_ProtocolHandler::cmdDraftStatus(const Command_DraftStatus &cmd, Server_Room *room, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }
    auto *re = new Response_Draft;
    re->set_game_id(cmd.game_id());
    const QSharedPointer<Server_DraftEvent> event = room->getDraftEvent(cmd.game_id());
    if (!event) {
        return answerDraft(rc, re, Response_Draft::NO_SUCH_EVENT);
    }
    event->status(QString::fromStdString(userInfo->name()), *re);
    return answerDraft(rc, re, Response_Draft::OK);
}

Response::ResponseCode
Server_ProtocolHandler::cmdJoinGame(const Command_JoinGame &cmd, Server_Room *room, ResponseContainer &rc)
{
    if (authState == NotLoggedIn) {
        return Response::RespLoginNeeded;
    }

    return room->processJoinGameCommand(cmd, rc, this);
}

void Server_ProtocolHandler::resetIdleTimer()
{
    lastActionMs = clock->elapsedMs();
    idleClientWarningSent = false;
}

namespace
{
/** Fills the pool response's status and message and returns the matching response code. */
Response::ResponseCode
fillPoolStatus(Response_PrereleasePool *re, Server_PrereleasePools::Status status, const QString &why)
{
    using S = Server_PrereleasePools::Status;
    switch (status) {
        case S::Ok:
            re->set_status(Response_PrereleasePool::OK);
            return Response::RespOk;
        case S::NoSuchEvent:
            re->set_status(Response_PrereleasePool::NO_SUCH_EVENT);
            re->set_message("There is no prerelease event with that id.");
            return Response::RespNameNotFound;
        case S::AlreadySubmitted:
            re->set_status(Response_PrereleasePool::ALREADY_SUBMITTED);
            re->set_message("You already submitted a pool for this event. Ask the host to clear it.");
            return Response::RespContextError;
        case S::NoPool:
            re->set_status(Response_PrereleasePool::NO_POOL);
            re->set_message("No pool was submitted for this event.");
            return Response::RespNameNotFound;
        case S::NotHost:
            re->set_status(Response_PrereleasePool::NOT_HOST);
            re->set_message("Only the event host can do that.");
            return Response::RespFunctionNotAllowed;
        case S::Invalid:
            re->set_status(Response_PrereleasePool::INVALID);
            re->set_message(("The pool was refused: " + why + ".").toStdString());
            return Response::RespContextError;
        case S::WindowClosed:
            re->set_status(Response_PrereleasePool::WINDOW_CLOSED);
            re->set_message("The trading window is closed. The host opens it before pools can be updated.");
            return Response::RespContextError;
    }
    return Response::RespInternalError;
}
/// #4682: whether @p userName holds a player's seat in the lobby game of event @p eventId. Fails closed when no lobby
/// game exists here.
bool mayOwnPool(Server *server, int eventId, const QString &userName)
{
    QReadLocker roomsLocker(&server->roomsLock);
    for (Server_Room *room : server->getRooms()) {
        QReadLocker gamesLocker(&room->gamesLock);
        Server_Game *lobby = room->getGames().value(eventId);
        if (!lobby) {
            continue;
        }
        QMutexLocker gameLocker(&lobby->gameMutex);
        for (Server_AbstractParticipant *participant : lobby->getParticipants()) {
            if (!participant->isSpectator() && QString::fromStdString(participant->getUserInfo()->name()) == userName) {
                return true;
            }
        }
        return false;
    }
    return false;
}
} // namespace

Response::ResponseCode Server_ProtocolHandler::cmdPrereleasePoolSubmit(const Command_PrereleasePoolSubmit &cmd,
                                                                       ResponseContainer &rc)
{
    const QString me = QString::fromStdString(userInfo->name());
    const QList<PrereleasePoolCard> cards(cmd.card().begin(), cmd.card().end());
    QString why;
    auto status = Server_PrereleasePools::Status::Invalid;
    if (!server->getPrereleasePools().hasEvent(cmd.event_id())) {
        status = Server_PrereleasePools::Status::NoSuchEvent;
    } else if (mayOwnPool(server, cmd.event_id(), me)) {
        status = server->getPrereleasePools().submit(cmd.event_id(), me, cards, &why);
    } else {
        why = QStringLiteral("you are not a player in this event");
    }
    auto *re = new Response_PrereleasePool;
    re->set_event_id(cmd.event_id());
    re->set_user_name(me.toStdString());
    if (status == Server_PrereleasePools::Status::Ok) {
        re->mutable_card()->CopyFrom(cmd.card());
        const QString code = server->getPrereleasePools().codeOf(cmd.event_id());
        if (!code.isEmpty()) {
            server->getPrereleaseStore().savePools(code, server->getPrereleasePools().poolsByCode().value(code));
        }
    }
    const Response::ResponseCode code = fillPoolStatus(re, status, why);
    rc.setResponseExtension(re);
    return code;
}

Response::ResponseCode Server_ProtocolHandler::cmdPrereleasePoolUpdate(const Command_PrereleasePoolUpdate &cmd,
                                                                       ResponseContainer &rc)
{
    const QString me = QString::fromStdString(userInfo->name());
    const QList<PrereleasePoolCard> cards(cmd.card().begin(), cmd.card().end());
    QString why;
    const auto status = server->getPrereleasePools().update(cmd.event_id(), me, cards, &why);
    auto *re = new Response_PrereleasePool;
    re->set_event_id(cmd.event_id());
    re->set_user_name(me.toStdString());
    if (status == Server_PrereleasePools::Status::Ok) {
        re->mutable_card()->CopyFrom(cmd.card());
        const QString code = server->getPrereleasePools().codeOf(cmd.event_id());
        if (!code.isEmpty()) {
            server->getPrereleaseStore().savePools(code, server->getPrereleasePools().poolsByCode().value(code));
        }
    }
    const Response::ResponseCode code = fillPoolStatus(re, status, why);
    rc.setResponseExtension(re);
    return code;
}

Response::ResponseCode Server_ProtocolHandler::cmdPrereleasePoolGet(const Command_PrereleasePoolGet &cmd,
                                                                    ResponseContainer &rc)
{
    const QString me = QString::fromStdString(userInfo->name());
    const QString who = cmd.user_name().empty() ? me : QString::fromStdString(cmd.user_name());
    QList<PrereleasePoolCard> cards;
    const auto status = server->getPrereleasePools().fetch(cmd.event_id(), me, who, cards);
    auto *re = new Response_PrereleasePool;
    re->set_event_id(cmd.event_id());
    re->set_user_name(who.toStdString());
    for (const PrereleasePoolCard &card : cards) {
        *re->add_card() = card;
    }
    const Response::ResponseCode code = fillPoolStatus(re, status, {});
    rc.setResponseExtension(re);
    return code;
}

Response::ResponseCode Server_ProtocolHandler::cmdQueryCardSupportBatch(const Command_QueryCardSupportBatch &cmd,
                                                                        ResponseContainer &rc)
{
    constexpr int kMaxNames = 400;
    if (cmd.card_names_size() > kMaxNames) {
        return Response::RespInvalidData;
    }
    const rules::CardScriptLibrary *library = server->getCardScriptLibrary();
    auto *re = new Response_CardSupportBatch;
    QSet<QString> seen;
    for (const std::string &raw : cmd.card_names()) {
        const QString name = QString::fromStdString(raw).trimmed();
        if (name.isEmpty() || raw.size() > size_t(MAX_TEXT_LENGTH) || seen.contains(name)) {
            continue;
        }
        seen.insert(name);
        Response_CardSupport verdict;
        serverrules::describeCardSupport(library, name, QString(), verdict);
        auto *entry = re->add_entries();
        entry->set_card_name(name.toStdString());
        entry->set_status(verdict.status());
        entry->set_summary(verdict.summary());
        for (const std::string &reason : verdict.reasons()) {
            entry->add_reasons(reason);
        }
    }
    rc.setResponseExtension(re);
    return Response::RespOk;
}

Response::ResponseCode Server_ProtocolHandler::cmdPrereleasePoolClear(const Command_PrereleasePoolClear &cmd,
                                                                      ResponseContainer &rc)
{
    const QString me = QString::fromStdString(userInfo->name());
    const QString who = QString::fromStdString(cmd.user_name());
    const auto status = server->getPrereleasePools().clear(cmd.event_id(), me, who);
    if (status == Server_PrereleasePools::Status::Ok) {
        const QString code = server->getPrereleasePools().codeOf(cmd.event_id());
        if (!code.isEmpty()) {
            server->getPrereleaseStore().savePools(code, server->getPrereleasePools().poolsByCode().value(code));
        }
    }
    auto *re = new Response_PrereleasePool;
    re->set_event_id(cmd.event_id());
    re->set_user_name(who.toStdString());
    const Response::ResponseCode code = fillPoolStatus(re, status, {});
    rc.setResponseExtension(re);
    return code;
}
