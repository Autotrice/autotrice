/** @file server_test_players_test.cpp
 *  @brief Admin-only test players (#2325): gating, adding and removing, acting as a test player, routing its private
 *  events to the controlling admin, and a 3-player game with two test players reaching turn 2. Also the #4662 checks on
 *  what a client sends: who may pass the turn, commands sent with a leave, and the size of a container.
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_protocolhandler.h"
#include "server_room.h"

#include <QMetaObject>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/get_pb_extension.h>
#include <libcockatrice/protocol/pb/command_change_zone_properties.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_del_counter.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_kick_from_game.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/command_reverse_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_test_player.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_join.pb.h>
#include <libcockatrice/protocol/pb/event_room_say.pb.h>
#include <libcockatrice/protocol/pb/event_user_message.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response_add_test_player.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/string_limits.h>
#include <libcockatrice/utility/zone_names.h>
#include <string>
#include <utility>
#include <vector>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

constexpr int kAdminId = 1;
constexpr int kPlainId = 2;
constexpr int kOtherAdminId = 3;
constexpr int kJudgeId = 4;
constexpr int kAdminDeckId = 7;
constexpr int kGiselaDeckId = 8;

QString deckText()
{
    DeckList deck;
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native();
}

/// The cards of both seats in the Gisela game below.
QString giselaDeckText()
{
    DeckList deck;
    for (const char *name : {"Gisela, Blade of Goldnight", "Test Obeka", "Test Adventurer", "Test Prophet",
                             "Test Squire", "Test Bear", "Test Assassin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 33; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native();
}

/// The admin owns saved decks 7 and 8; every other (deck, user) pair is refused the way the SQL database refuses it.
class DeckDatabase : public Servatrice_InMemoryDatabaseInterface
{
public:
    QList<int> deckOwnersAsked;
    QSet<QString> storedPlayers;
    bool stored = false;
    QStringList loggedMessages;

    void logMessage(const int /*senderId*/,
                    const QString & /*senderName*/,
                    const QString & /*senderIp*/,
                    const QString &message,
                    LogMessage_TargetType /*targetType*/,
                    const int /*targetId*/,
                    const QString & /*targetName*/,
                    const QString & /*channel*/) override
    {
        loggedMessages.append(message);
    }

    bool userExists(const QString &user) override
    {
        return user == "admin" || user == "plain" || user == "other-admin" || user == "judge";
    }

    DeckList *getDeckFromDatabase(int deckId, int userId) override
    {
        deckOwnersAsked.append(userId);
        if ((deckId != kAdminDeckId && deckId != kGiselaDeckId) || userId != kAdminId) {
            throw Response::RespNameNotFound;
        }
        return new DeckList(deckId == kGiselaDeckId ? giselaDeckText() : deckText());
    }

    void storeGameInformation(const QString & /*roomName*/,
                              const QStringList & /*roomGameTypes*/,
                              const ServerInfo_Game & /*gameInfo*/,
                              const QSet<QString> &allPlayersEver,
                              const QSet<QString> & /*allSpectatorsEver*/,
                              const QList<GameReplay *> & /*replayList*/) override
    {
        stored = true;
        storedPlayers = allPlayersEver;
    }
};

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int /*max*/) override
    {
        return static_cast<unsigned int>(min);
    }
};

class FakeServer : public Server
{
public:
    explicit FakeServer(Server_DatabaseInterface *db)
    {
        setDatabaseInterface(db);
    }
    using Server::externalRoomSay;
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
    bool getAllowTestPlayers() const override
    {
        return allowTestPlayers;
    }
    bool allowTestPlayers = true;
    rules::CardScriptLibrary library;
    bool hasLibrary = false;
    int commandCountLimit = 0; // 0: commands are not flood-counted
    int getCommandCountingInterval() const override
    {
        return commandCountLimit > 0 ? 10 : 0;
    }
    int getMaxCommandCountPerInterval() const override
    {
        return commandCountLimit;
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

class TestHandler : public Server_ProtocolHandler
{
public:
    TestHandler(Server *_server, Server_DatabaseInterface *_db) : Server_ProtocolHandler(_server, _db)
    {
    }

    QString getAddress() const override
    {
        return {};
    }
    QString getConnectionType() const override
    {
        return {};
    }

    Response lastResponse;
    std::vector<GameEventContainer> gameEvents;
    std::vector<std::string> chat; // the text of every room, channel and private message received

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponse = item.response();
        } else if (item.message_type() == ServerMessage::ROOM_EVENT) {
            const RoomEvent &event = item.room_event();
            if (event.HasExtension(Event_RoomSay::ext)) {
                chat.push_back(event.GetExtension(Event_RoomSay::ext).message());
            }
        } else if (item.message_type() == ServerMessage::SESSION_EVENT) {
            const SessionEvent &event = item.session_event();
            if (event.HasExtension(Event_UserMessage::ext)) {
                chat.push_back(event.GetExtension(Event_UserMessage::ext).message());
            }
        } else if (item.message_type() == ServerMessage::GAME_EVENT_CONTAINER) {
            gameEvents.push_back(item.game_event_container());
        }
    }
};

class TestPlayersTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    DeckDatabase db;
    FakeServer server{&db};
    Server_Room *room = nullptr;
    int nextCmdId = 1;
    TestHandler admin{&server, &db};
    TestHandler plain{&server, &db};
    TestHandler otherAdmin{&server, &db};
    TestHandler judge{&server, &db};

    void SetUp() override
    {
        rng = &testRng;
        addUser("admin", kAdminId, ServerInfo_User::IsAdmin);
        addUser("plain", kPlainId, 0);
        addUser("other-admin", kOtherAdminId, ServerInfo_User::IsAdmin);
        addUser("judge", kJudgeId, ServerInfo_User::IsJudge);
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
    }

    void TearDown() override
    {
        delete room; // the games and their players go while the handlers are still alive
        room = nullptr;
        rng = nullptr;
    }

    void addUser(const char *name, int id, int extraLevel)
    {
        ServerInfo_User user;
        user.set_name(name);
        user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered | extraLevel);
        user.set_id(id);
        db.addUser(user);
    }

    Response::ResponseCode send(TestHandler &h, const CommandContainer &cont)
    {
        h.processCommandContainer(cont);
        return h.lastResponse.response_code();
    }

    void login(TestHandler &h, const char *name)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        auto *loginCmd = cont.add_session_command()->MutableExtension(Command_Login::ext);
        loginCmd->set_user_name(name);
        loginCmd->add_clientfeatures(COMMANDER_RULES_CLIENT_FEATURE);
        ASSERT_EQ(send(h, cont), Response::RespOk);

        CommandContainer joinRoom;
        joinRoom.set_cmd_id(nextCmdId++);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->set_room_id(1);
        ASSERT_EQ(send(h, joinRoom), Response::RespOk);
    }

    Server_Game *createGame(TestHandler &h, int maxPlayers, bool automated = false, bool commander = false)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        cont.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description("g");
        cmd.set_max_players(maxPlayers);
        cmd.set_spectators_allowed(true);
        if (automated) {
            cmd.set_automate_card_effects(true);
            cmd.set_starting_life_total(40);
        }
        cmd.set_commander_rules(commander);
        cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->CopyFrom(cmd);
        if (send(h, cont) != Response::RespOk) {
            return nullptr;
        }
        Server_Game *newest = nullptr;
        for (Server_Game *game : room->getGames()) {
            if (!newest || game->getGameId() > newest->getGameId()) {
                newest = game;
            }
        }
        return newest;
    }

    Response::ResponseCode joinGame(TestHandler &h, Server_Game *game, bool spectator = false, bool asJudge = false)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        cont.set_room_id(1);
        auto *join = cont.add_room_command()->MutableExtension(Command_JoinGame::ext);
        join->set_game_id(game->getGameId());
        join->set_spectator(spectator);
        join->set_join_as_judge(asJudge);
        return send(h, cont);
    }

    Response::ResponseCode gameCommand(TestHandler &h, Server_Game *game, const GameCommand &command, int acting = -1)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        cont.set_game_id(game->getGameId());
        if (acting >= 0) {
            cont.set_acting_player_id(acting);
        }
        cont.add_game_command()->CopyFrom(command);
        return send(h, cont);
    }

    Response::ResponseCode addTestPlayer(TestHandler &h,
                                         Server_Game *game,
                                         int deckId = kAdminDeckId,
                                         const std::string &name = {},
                                         bool ready = true)
    {
        GameCommand command;
        auto *add = command.MutableExtension(Command_AddTestPlayer::ext);
        add->set_deck_id(deckId);
        add->set_ready(ready);
        if (!name.empty()) {
            add->set_name(name);
        }
        return gameCommand(h, game, command);
    }

    static int addedPlayerId(const TestHandler &h)
    {
        return h.lastResponse.HasExtension(Response_AddTestPlayer::ext)
                   ? h.lastResponse.GetExtension(Response_AddTestPlayer::ext).player_id()
                   : -1;
    }

    Response::ResponseCode removeTestPlayer(TestHandler &h, Server_Game *game, int playerId)
    {
        GameCommand command;
        command.MutableExtension(Command_RemoveTestPlayer::ext)->set_player_id(playerId);
        return gameCommand(h, game, command);
    }

    static int ownPlayerId(Server_Game *game, const char *name)
    {
        for (Server_AbstractParticipant *participant : game->getParticipants()) {
            if (participant->getUserInfo()->name() == name) {
                return participant->getPlayerId();
            }
        }
        return -1;
    }

    Response::ResponseCode keep(TestHandler &h, Server_Game *game, int acting = -1)
    {
        GameCommand command;
        command.MutableExtension(Command_KeepHand::ext);
        return gameCommand(h, game, command, acting);
    }

    static void startGame(Server_Game *game)
    {
        // The server queues the start on the event loop; there is none here, so run what that slot would run.
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    }
};

TEST_F(TestPlayersTest, RefusedWhenTheServerFlagIsOff)
{
    server.allowTestPlayers = false;
    login(admin, "admin");
    Server_Game *game = createGame(admin, 4);
    ASSERT_NE(game, nullptr);

    EXPECT_EQ(addTestPlayer(admin, game), Response::RespFunctionNotAllowed);
    EXPECT_EQ(game->getPlayerCount(), 1);
    EXPECT_TRUE(db.deckOwnersAsked.isEmpty()); // refused before any deck is read

    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hi");
    EXPECT_EQ(gameCommand(admin, game, say, ownPlayerId(game, "admin") + 1), Response::RespFunctionNotAllowed);
}

TEST_F(TestPlayersTest, TurningTheFlagOffStopsActingForExistingTestPlayers)
{
    login(admin, "admin");
    Server_Game *game = createGame(admin, 4);
    ASSERT_NE(game, nullptr);
    ASSERT_EQ(addTestPlayer(admin, game, kAdminDeckId, {}, false), Response::RespOk);
    const int testId = addedPlayerId(admin);

    server.allowTestPlayers = false;
    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    EXPECT_EQ(gameCommand(admin, game, ready, testId), Response::RespFunctionNotAllowed);
    EXPECT_EQ(removeTestPlayer(admin, game, testId), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(game->getPlayer(testId)->getReadyStart());
}

TEST_F(TestPlayersTest, RefusedForNonAdmins)
{
    login(plain, "plain");
    Server_Game *game = createGame(plain, 4);
    ASSERT_NE(game, nullptr);
    EXPECT_EQ(addTestPlayer(plain, game), Response::RespFunctionNotAllowed);
    EXPECT_EQ(game->getPlayerCount(), 1);

    // A non-admin cannot act for an admin's test player, and neither can an admin who does not control it.
    login(admin, "admin");
    login(otherAdmin, "other-admin");
    ASSERT_EQ(joinGame(admin, game), Response::RespOk);
    ASSERT_EQ(joinGame(otherAdmin, game), Response::RespOk);
    ASSERT_EQ(addTestPlayer(admin, game, kAdminDeckId, {}, false), Response::RespOk);
    const int testId = addedPlayerId(admin);
    ASSERT_GE(testId, 0);

    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    EXPECT_EQ(gameCommand(plain, game, ready, testId), Response::RespFunctionNotAllowed);
    EXPECT_EQ(gameCommand(otherAdmin, game, ready, testId), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(game->getPlayer(testId)->getReadyStart());
    EXPECT_EQ(removeTestPlayer(plain, game, testId), Response::RespFunctionNotAllowed);
    EXPECT_EQ(removeTestPlayer(otherAdmin, game, testId), Response::RespNameNotFound);
    // A spectating admin cannot seat one either, and a judge cannot slip one in through an admin's seat.
    ASSERT_EQ(removeTestPlayer(admin, game, testId), Response::RespOk);
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ASSERT_EQ(gameCommand(otherAdmin, game, leave), Response::RespOk);
    ASSERT_EQ(joinGame(otherAdmin, game, true), Response::RespOk);
    EXPECT_EQ(addTestPlayer(otherAdmin, game), Response::RespFunctionNotAllowed);
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(ownPlayerId(game, "admin"));
    judgeCmd->add_game_command()->MutableExtension(Command_AddTestPlayer::ext)->set_deck_id(kAdminDeckId);
    gameCommand(judge, game, wrapped);
    EXPECT_EQ(game->getPlayerCount(), 2);
    // A real seat is never a test player to act for.
    EXPECT_EQ(gameCommand(admin, game, ready, ownPlayerId(game, "plain")), Response::RespFunctionNotAllowed);
}

TEST_F(TestPlayersTest, AddAndRemove)
{
    login(admin, "admin");
    Server_Game *game = createGame(admin, 3);
    ASSERT_NE(game, nullptr);
    const int adminSeat = ownPlayerId(game, "admin");

    // Only the admin's own saved decks load.
    EXPECT_EQ(addTestPlayer(admin, game, 99), Response::RespNameNotFound);
    EXPECT_EQ(game->getPlayerCount(), 1);

    ASSERT_EQ(addTestPlayer(admin, game), Response::RespOk);
    const int testId = addedPlayerId(admin);
    ASSERT_GE(testId, 0);
    EXPECT_EQ(db.deckOwnersAsked.last(), kAdminId);
    Server_AbstractPlayer *testPlayer = game->getPlayer(testId);
    ASSERT_NE(testPlayer, nullptr);
    EXPECT_TRUE(testPlayer->isTestPlayer());
    EXPECT_EQ(testPlayer->getTestPlayerControllerId(), adminSeat);
    EXPECT_EQ(testPlayer->getUserInfo()->name(), "Test player 1");
    EXPECT_EQ(testPlayer->getUserInterface(), nullptr);
    EXPECT_TRUE(testPlayer->getReadyStart());
    EXPECT_EQ(game->getPlayerCount(), 2);
    EXPECT_TRUE(game->getSeatOrder().contains(testId));

    // Everyone learns it is a test player from its join event.
    bool sawJoin = false;
    for (const GameEventContainer &cont : admin.gameEvents) {
        for (const GameEvent &event : cont.event_list()) {
            if (event.HasExtension(Event_Join::ext)) {
                const auto &props = event.GetExtension(Event_Join::ext).player_properties();
                if (props.player_id() == testId) {
                    sawJoin = props.test_player() && props.test_player_controller_id() == adminSeat;
                }
            }
        }
    }
    EXPECT_TRUE(sawJoin);

    EXPECT_EQ(addTestPlayer(admin, game, kAdminDeckId, "test PLAYER 1"), Response::RespUsernameInvalid);
    EXPECT_EQ(addTestPlayer(admin, game, kAdminDeckId, std::string(41, 'x')), Response::RespUsernameInvalid);
    EXPECT_EQ(addTestPlayer(admin, game, kAdminDeckId, "plain"), Response::RespUsernameInvalid); // a real user's name
    EXPECT_EQ(addTestPlayer(admin, game, kAdminDeckId, "evil\u202Ename"), Response::RespUsernameInvalid);
    ASSERT_EQ(addTestPlayer(admin, game, kAdminDeckId, "Bob the tester", false), Response::RespOk);
    const int bobId = addedPlayerId(admin);
    EXPECT_EQ(game->getPlayer(bobId)->getUserInfo()->name(), "Bob the tester");
    EXPECT_EQ(addTestPlayer(admin, game), Response::RespGameFull);

    EXPECT_EQ(removeTestPlayer(admin, game, adminSeat), Response::RespNameNotFound); // not a test player
    EXPECT_EQ(removeTestPlayer(admin, game, testId), Response::RespOk);
    EXPECT_EQ(game->getPlayer(testId), nullptr);
    EXPECT_FALSE(game->getSeatOrder().contains(testId));
    EXPECT_EQ(game->getPlayerCount(), 2);
    EXPECT_EQ(removeTestPlayer(admin, game, testId), Response::RespNameNotFound);

    // A test player cannot seat or remove test players.
    GameCommand add;
    add.MutableExtension(Command_AddTestPlayer::ext)->set_deck_id(kAdminDeckId);
    EXPECT_EQ(gameCommand(admin, game, add, bobId), Response::RespFunctionNotAllowed);
}

TEST_F(TestPlayersTest, ActingAsTheTestPlayer)
{
    login(admin, "admin");
    Server_Game *game = createGame(admin, 4);
    ASSERT_NE(game, nullptr);
    ASSERT_EQ(addTestPlayer(admin, game, kAdminDeckId, {}, false), Response::RespOk);
    const int testId = addedPlayerId(admin);
    Server_AbstractPlayer *testPlayer = game->getPlayer(testId);
    ASSERT_NE(testPlayer, nullptr);
    EXPECT_FALSE(testPlayer->getReadyStart());

    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    EXPECT_EQ(gameCommand(admin, game, ready, testId), Response::RespOk);
    EXPECT_TRUE(testPlayer->getReadyStart());

    // Its deck is chosen from the admin's saved decks too.
    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck_id(kAdminDeckId);
    EXPECT_EQ(gameCommand(admin, game, select, testId), Response::RespOk);
    EXPECT_EQ(db.deckOwnersAsked.last(), kAdminId);

    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("hello from the test seat");
    EXPECT_EQ(gameCommand(admin, game, say, testId), Response::RespOk);

    // Seat changes always come from the admin's own seat.
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    EXPECT_EQ(gameCommand(admin, game, leave, testId), Response::RespFunctionNotAllowed);
    EXPECT_NE(game->getPlayer(testId), nullptr);

    // The admin leaving takes their test players along.
    login(plain, "plain");
    ASSERT_EQ(joinGame(plain, game), Response::RespOk);
    EXPECT_EQ(gameCommand(admin, game, leave), Response::RespOk);
    EXPECT_EQ(game->getPlayer(testId), nullptr);
    EXPECT_EQ(game->getPlayerCount(), 1);
    EXPECT_EQ(game->getHostId(), ownPlayerId(game, "plain"));
}

TEST_F(TestPlayersTest, ThreePlayerGameWithTwoTestPlayersReachesTurnTwo)
{
    login(admin, "admin");
    login(plain, "plain");
    Server_Game *game = createGame(admin, 3);
    ASSERT_NE(game, nullptr);
    const int adminSeat = ownPlayerId(game, "admin");
    ASSERT_EQ(addTestPlayer(admin, game), Response::RespOk);
    const int firstTest = addedPlayerId(admin);
    ASSERT_EQ(addTestPlayer(admin, game), Response::RespOk);
    const int secondTest = addedPlayerId(admin);
    EXPECT_EQ(game->getPlayerCount(), 3);

    // A spectator sees the game, never the test players' hands.
    CommandContainer spectate;
    spectate.set_cmd_id(nextCmdId++);
    spectate.set_room_id(1);
    auto *join = spectate.add_room_command()->MutableExtension(Command_JoinGame::ext);
    join->set_game_id(game->getGameId());
    join->set_spectator(true);
    ASSERT_EQ(send(plain, spectate), Response::RespOk);

    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
    ASSERT_EQ(gameCommand(admin, game, select), Response::RespOk);
    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    ASSERT_EQ(gameCommand(admin, game, ready), Response::RespOk);
    admin.gameEvents.clear();
    plain.gameEvents.clear();
    startGame(game);
    ASSERT_TRUE(game->getGameStarted());
    ASSERT_EQ(keep(admin, game), Response::RespOk);
    ASSERT_EQ(keep(admin, game, secondTest), Response::RespOk);

    // The test players start with an opening hand (#2584); the admin draws their own. The admin sees the test player's
    // cards; the spectator sees only how many were drawn.
    for (const int testSeat : {firstTest, secondTest}) {
        EXPECT_EQ(game->getPlayer(testSeat)->getZones().value(ZoneNames::HAND)->getCards().size(), 7);
        EXPECT_EQ(game->getPlayer(testSeat)->getZones().value(ZoneNames::DECK)->getCards().size(), 33);
    }
    EXPECT_TRUE(game->getPlayer(adminSeat)->getZones().value(ZoneNames::HAND)->getCards().isEmpty());
    EXPECT_FALSE(game->hasUndoEntries()) << "the opening hands are part of the start, nothing to undo";
    auto drawnCardsSeen = [firstTest](const TestHandler &h) {
        int seen = -1;
        for (const GameEventContainer &cont : h.gameEvents) {
            for (const GameEvent &event : cont.event_list()) {
                if (event.player_id() == firstTest && event.HasExtension(Event_DrawCards::ext)) {
                    seen = event.GetExtension(Event_DrawCards::ext).cards_size();
                }
            }
        }
        return seen;
    };
    EXPECT_EQ(drawnCardsSeen(admin), 7);
    EXPECT_EQ(drawnCardsSeen(plain), 0);

    // An opening hand can still be mulliganed while its player has not kept; the new hand is the one kept.
    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(6);
    ASSERT_EQ(gameCommand(admin, game, mulligan, firstTest), Response::RespOk);
    EXPECT_EQ(game->getPlayer(firstTest)->getZones().value(ZoneNames::HAND)->getCards().size(), 6);
    ASSERT_EQ(keep(admin, game, firstTest), Response::RespOk);

    // The admin draws for a test player and sees the card; the spectator sees only that a card was drawn.
    admin.gameEvents.clear();
    plain.gameEvents.clear();
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(gameCommand(admin, game, draw, firstTest), Response::RespOk);
    EXPECT_EQ(drawnCardsSeen(admin), 1);
    EXPECT_EQ(drawnCardsSeen(plain), 0);

    // Pass turns, each by the seat whose turn it is, until turn 2.
    for (int guard = 0; guard < 10 && game->turn().getTurnNumber() < 2; ++guard) {
        const int active = game->turn().getActivePlayer();
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        const int acting = (active < 0 || active == adminSeat) ? -1 : active;
        ASSERT_EQ(gameCommand(admin, game, next, acting), Response::RespOk);
    }
    EXPECT_GE(game->turn().getTurnNumber(), 2);
    EXPECT_TRUE(game->turn().getActivePlayer() == adminSeat || game->turn().getActivePlayer() == firstTest ||
                game->turn().getActivePlayer() == secondTest);

    // Test players never reach game history or replay access.
    delete room;
    room = nullptr;
    ASSERT_TRUE(db.stored);
    EXPECT_EQ(db.storedPlayers, QSet<QString>{QStringLiteral("admin")});
}

TEST_F(TestPlayersTest, AdminLeavingOnTheTestPlayersTurnPassesTheTurnOn)
{
    login(admin, "admin");
    login(plain, "plain");
    login(otherAdmin, "other-admin");
    Server_Game *game = createGame(admin, 4);
    ASSERT_NE(game, nullptr);
    const int adminSeat = ownPlayerId(game, "admin");
    ASSERT_EQ(addTestPlayer(admin, game), Response::RespOk);
    const int testId = addedPlayerId(admin);
    ASSERT_EQ(joinGame(plain, game), Response::RespOk);
    const int plainSeat = ownPlayerId(game, "plain");
    ASSERT_EQ(joinGame(otherAdmin, game), Response::RespOk);
    const int otherSeat = ownPlayerId(game, "other-admin");
    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    for (TestHandler *h : {&admin, &plain, &otherAdmin}) {
        ASSERT_EQ(gameCommand(*h, game, select), Response::RespOk);
        ASSERT_EQ(gameCommand(*h, game, ready), Response::RespOk);
    }
    startGame(game);
    ASSERT_TRUE(game->getGameStarted());
    ASSERT_EQ(keep(admin, game), Response::RespOk);
    ASSERT_EQ(keep(admin, game, testId), Response::RespOk);
    ASSERT_EQ(keep(plain, game), Response::RespOk);
    ASSERT_EQ(keep(otherAdmin, game), Response::RespOk);

    for (int guard = 0; guard < 10 && game->turn().getActivePlayer() != testId; ++guard) {
        const int active = game->turn().getActivePlayer();
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        TestHandler &sender = active == plainSeat ? plain : (active == otherSeat ? otherAdmin : admin);
        ASSERT_EQ(gameCommand(sender, game, next), Response::RespOk);
    }
    ASSERT_EQ(game->turn().getActivePlayer(), testId);

    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ASSERT_EQ(gameCommand(admin, game, leave), Response::RespOk);
    EXPECT_EQ(game->getPlayer(testId), nullptr);
    EXPECT_EQ(game->getPlayer(adminSeat), nullptr);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_TRUE(game->turn().getActivePlayer() == plainSeat || game->turn().getActivePlayer() == otherSeat);
}

// #4662: server checks on what a client sends, on a started three-seat game. The game goes on after one seat leaves.
class ServerInputValidationTest : public TestPlayersTest
{
protected:
    Server_Game *startThreeSeatGame(bool automated = false, bool commander = false)
    {
        login(admin, "admin");
        login(plain, "plain");
        login(otherAdmin, "other-admin");
        Server_Game *game = createGame(admin, 3, automated, commander);
        if (!game || joinGame(plain, game) != Response::RespOk || joinGame(otherAdmin, game) != Response::RespOk) {
            return nullptr;
        }
        GameCommand select;
        select.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
        GameCommand ready;
        ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
        for (TestHandler *h : {&admin, &plain, &otherAdmin}) {
            if (gameCommand(*h, game, select) != Response::RespOk || gameCommand(*h, game, ready) != Response::RespOk) {
                return nullptr;
            }
        }
        startGame(game);
        for (TestHandler *h : {&admin, &plain, &otherAdmin}) {
            keep(*h, game);
        }
        return game->getGameStarted() ? game : nullptr;
    }

    TestHandler &handlerFor(Server_Game *game, int seat)
    {
        if (seat == ownPlayerId(game, "plain")) {
            return plain;
        }
        return seat == ownPlayerId(game, "other-admin") ? otherAdmin : admin;
    }

    static int countEvents(const TestHandler &h, int playerId, int extensionNumber)
    {
        int seen = 0;
        for (const GameEventContainer &cont : h.gameEvents) {
            for (const GameEvent &event : cont.event_list()) {
                if (event.player_id() == playerId && getPbExtension(event) == extensionNumber) {
                    ++seen;
                }
            }
        }
        return seen;
    }
};

// CR 102.1, CR 500.2: the turn belongs to the active player; another seat cannot end it for them.
TEST_F(ServerInputValidationTest, OnlyTheActivePlayerPassesTheTurn)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    const int turn = game->turn().getTurnNumber();
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    for (const char *name : {"admin", "plain", "other-admin"}) {
        const int seat = ownPlayerId(game, name);
        if (seat == active) {
            continue;
        }
        EXPECT_EQ(gameCommand(handlerFor(game, seat), game, next), Response::RespContextError) << name;
        EXPECT_EQ(game->turn().getActivePlayer(), active) << name;
        EXPECT_EQ(game->turn().getTurnNumber(), turn) << name;
    }

    // A judge still passes it for the active player.
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(active == ownPlayerId(game, "plain") ? ownPlayerId(game, "admin")
                                                                 : ownPlayerId(game, "plain"));
    judgeCmd->add_game_command()->MutableExtension(Command_NextTurn::ext);
    EXPECT_EQ(gameCommand(judge, game, wrapped), Response::RespOk);
    EXPECT_NE(game->turn().getActivePlayer(), active);

    // The active player passes their own.
    const int nowActive = game->turn().getActivePlayer();
    EXPECT_EQ(gameCommand(handlerFor(game, nowActive), game, next), Response::RespOk);
    EXPECT_NE(game->turn().getActivePlayer(), nowActive);
}

// A player who drops keeps their seat with no client; the others can still pass that turn and play on.
TEST_F(ServerInputValidationTest, AnotherSeatPassesTheTurnOfAPlayerWhoDropped)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    const int turn = game->turn().getTurnNumber();
    int other = -1;
    for (const char *name : {"admin", "plain", "other-admin"}) {
        if (ownPlayerId(game, name) != active) {
            other = ownPlayerId(game, name);
            break;
        }
    }
    ASSERT_NE(other, -1);
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    ASSERT_EQ(gameCommand(handlerFor(game, other), game, next), Response::RespContextError);

    Server_AbstractParticipant *dropped = game->getParticipants().value(active);
    ASSERT_NE(dropped, nullptr);
    dropped->disconnectClient();
    ASSERT_EQ(game->getParticipants().value(active), dropped); // still seated

    EXPECT_EQ(gameCommand(handlerFor(game, other), game, next), Response::RespOk);
    EXPECT_NE(game->turn().getActivePlayer(), active);
    EXPECT_GT(game->turn().getTurnNumber(), turn);

    // The new active player is connected: the third seat still can't pass for them.
    const int nowActive = game->turn().getActivePlayer();
    for (const char *name : {"admin", "plain", "other-admin"}) {
        const int seat = ownPlayerId(game, name);
        if (seat == active || seat == nowActive) {
            continue;
        }
        EXPECT_EQ(gameCommand(handlerFor(game, seat), game, next), Response::RespContextError) << name;
        EXPECT_EQ(game->turn().getActivePlayer(), nowActive) << name;
    }
}

// A container runs its commands last to first: the leave runs, then the draw would run on a seat with no zones.
TEST_F(ServerInputValidationTest, CommandsSentWithALeaveDoNotRunForTheSeatThatLeft)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    cont.set_game_id(game->getGameId());
    cont.add_game_command()->MutableExtension(Command_DrawCards::ext)->set_number(1);
    cont.add_game_command()->MutableExtension(Command_GameSay::ext)->set_message("after leaving");
    cont.add_game_command()->MutableExtension(Command_LeaveGame::ext);
    admin.gameEvents.clear();
    send(plain, cont);

    EXPECT_EQ(game->getPlayer(plainSeat), nullptr);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_EQ(countEvents(admin, plainSeat, Event_GameSay::ext.number()), 0);
    EXPECT_EQ(countEvents(admin, plainSeat, Event_DrawCards::ext.number()), 0);
}

// #4681: a judge changes the game through a seat, never who sits in it. Nothing in the same judge command runs.
TEST_F(ServerInputValidationTest, AJudgeCommandCannotChangeSeating)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(plainSeat);
    judgeCmd->add_game_command()->MutableExtension(Command_LeaveGame::ext);
    judgeCmd->add_game_command()->MutableExtension(Command_DrawCards::ext)->set_number(1);
    admin.gameEvents.clear();
    EXPECT_EQ(gameCommand(judge, game, wrapped), Response::RespFunctionNotAllowed);
    EXPECT_NE(game->getPlayer(plainSeat), nullptr);
    EXPECT_EQ(countEvents(admin, plainSeat, Event_DrawCards::ext.number()), 0);

    const auto refused = [&](auto fill) {
        GameCommand command;
        auto *outer = command.MutableExtension(Command_Judge::ext);
        outer->set_target_id(plainSeat);
        fill(outer->add_game_command());
        return gameCommand(judge, game, command);
    };
    EXPECT_EQ(refused([](GameCommand *c) { c->MutableExtension(Command_KickFromGame::ext)->set_player_id(0); }),
              Response::RespFunctionNotAllowed);
    EXPECT_EQ(refused([](GameCommand *c) { c->MutableExtension(Command_Judge::ext)->set_target_id(0); }),
              Response::RespFunctionNotAllowed);
    EXPECT_EQ(refused([](GameCommand *c) { c->MutableExtension(Command_RemoveTestPlayer::ext)->set_player_id(0); }),
              Response::RespFunctionNotAllowed);
    EXPECT_EQ(refused([](GameCommand *c) { c->MutableExtension(Command_AddTestPlayer::ext)->set_deck_id(7); }),
              Response::RespFunctionNotAllowed);
    EXPECT_EQ(game->getPlayerCount(), 3);
}

// #4681: what a judge command carries counts against the flood limit like the same commands sent on their own.
TEST_F(ServerInputValidationTest, CommandsAJudgeSendsAreFloodCounted)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    server.commandCountLimit = 3;
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(ownPlayerId(game, "plain"));
    for (int i = 0; i < 4; ++i) {
        judgeCmd->add_game_command()->MutableExtension(Command_GameSay::ext)->set_message("x");
    }
    EXPECT_EQ(gameCommand(judge, game, wrapped), Response::RespChatFlood);
}

// #4682: room commands are flood-counted.
TEST_F(ServerInputValidationTest, RoomCommandsAreFloodCounted)
{
    login(admin, "admin");
    server.commandCountLimit = 2;
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    cont.set_room_id(1);
    for (int i = 0; i < 4; ++i) {
        cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->set_max_players(2);
    }
    EXPECT_EQ(send(admin, cont), Response::RespChatFlood);
    EXPECT_EQ(room->getGames().size(), 2);
}

// #4682: rooms have their own flood budget, so room use never gets a game action refused.
TEST_F(ServerInputValidationTest, RoomCommandsDoNotSpendTheGameBudget)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    server.commandCountLimit = 2;
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    cont.set_room_id(1);
    cont.add_room_command()->MutableExtension(Command_RoomSay::ext)->set_message("gg");
    cont.add_room_command()->MutableExtension(Command_RoomSay::ext)->set_message("hf");
    ASSERT_EQ(send(admin, cont), Response::RespOk);

    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message("x");
    EXPECT_EQ(gameCommand(admin, game, say), Response::RespOk);
}

// #4682: the log gets what is delivered, not everything that was sent.
TEST_F(ServerInputValidationTest, APrivateMessageIsLoggedCapped)
{
    login(admin, "admin");
    login(plain, "plain");
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    auto *message = cont.add_session_command()->MutableExtension(Command_Message::ext);
    message->set_user_name("plain");
    message->set_message(std::string(MAX_TEXT_LENGTH + 100, 'a'));
    ASSERT_EQ(send(admin, cont), Response::RespOk);
    ASSERT_EQ(db.loggedMessages.size(), 1);
    EXPECT_EQ(db.loggedMessages.first().size(), MAX_TEXT_LENGTH);
}

// #4682: a message relayed from another server is capped in bytes too.
TEST_F(ServerInputValidationTest, ARelayedRoomMessageIsCappedInBytes)
{
    server.externalRoomSay(1, "remote", QString(MAX_TEXT_LENGTH, QChar(0x00e9)), QString());
    ASSERT_EQ(db.loggedMessages.size(), 1);
    EXPECT_LE(db.loggedMessages.first().toUtf8().size(), MAX_TEXT_LENGTH);
    EXPECT_EQ(db.loggedMessages.first(), QString(MAX_TEXT_LENGTH / 2, QChar(0x00e9)));
}

// #4682: the byte caps end on a character, not in the middle of one.
TEST(ServerStringLimits, ByteCapsDoNotSplitACharacter)
{
    const std::string accent = "\xc3\xa9";       // two bytes
    const std::string card = "\xf0\x9f\x83\x8f"; // four bytes
    EXPECT_EQ(textFromStdString(std::string(MAX_TEXT_LENGTH - 1, 'a') + accent),
              QString(MAX_TEXT_LENGTH - 1, QChar('a')));
    EXPECT_EQ(nameFromStdString(std::string(MAX_NAME_LENGTH - 3, 'a') + card),
              QString(MAX_NAME_LENGTH - 3, QChar('a')));
    EXPECT_EQ(fileFromStdString(std::string(MAX_FILE_LENGTH - 1, 'a') + accent).size(), MAX_FILE_LENGTH - 1);
    EXPECT_EQ(textFromStdString(std::string(MAX_TEXT_LENGTH - 2, 'a') + accent).size(), MAX_TEXT_LENGTH - 1);
}

// #4682 follow-up: a view of the whole zone (-1) counts every card in it as looked at.
TEST_F(ServerInputValidationTest, AWholeZoneViewCountsAsLookedAt)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    Server_AbstractPlayer *player = game->getPlayer(ownPlayerId(game, "plain"));
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    ASSERT_FALSE(deck->getCards().isEmpty());
    GameCommand dump;
    auto *cmd = dump.MutableExtension(Command_DumpZone::ext);
    cmd->set_player_id(player->getPlayerId());
    cmd->set_zone_name(ZoneNames::DECK);
    cmd->set_number_cards(-1);
    ASSERT_EQ(gameCommand(handlerFor(game, player->getPlayerId()), game, dump), Response::RespOk);
    EXPECT_EQ(deck->getCardsBeingLookedAt(), int(deck->getCards().size()));
    EXPECT_TRUE(deck->isCardAtPosLookedAt(int(deck->getCards().size()) - 1));
}

// #4682: a container runs last to first, so the leave runs before the other command.
TEST_F(ServerInputValidationTest, NoRoomCommandRunsAfterLeavingTheRoom)
{
    login(admin, "admin");
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    cont.set_room_id(1);
    cont.add_room_command()->MutableExtension(Command_CreateGame::ext)->set_max_players(2);
    cont.add_room_command()->MutableExtension(Command_LeaveRoom::ext);
    send(admin, cont);
    EXPECT_EQ(room->getGames().size(), 0);
}

// #4682: a game has at least one seat and at most the number the client offers.
TEST_F(ServerInputValidationTest, TheNumberOfSeatsIsBounded)
{
    login(admin, "admin");
    for (const int refused : {0, -1, 101, 1000000}) {
        EXPECT_EQ(createGame(admin, refused), nullptr) << refused;
        EXPECT_EQ(admin.lastResponse.response_code(), Response::RespContextError) << refused;
    }
    EXPECT_NE(createGame(admin, 1), nullptr);
    EXPECT_NE(createGame(admin, 100), nullptr);
}

// #4682: chat text is capped whether or not messages are counted.
TEST_F(ServerInputValidationTest, ChatTextIsCapped)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const std::string longText(10000, 'x');
    GameCommand say;
    say.MutableExtension(Command_GameSay::ext)->set_message(longText);
    admin.gameEvents.clear();
    ASSERT_EQ(gameCommand(plain, game, say), Response::RespOk);
    int gameChats = 0;
    for (const GameEventContainer &cont : admin.gameEvents) {
        for (const GameEvent &event : cont.event_list()) {
            if (event.HasExtension(Event_GameSay::ext)) {
                EXPECT_EQ(event.GetExtension(Event_GameSay::ext).message().size(), size_t(0xfff));
                ++gameChats;
            }
        }
    }
    EXPECT_EQ(gameChats, 1);

    admin.chat.clear();
    CommandContainer roomSay;
    roomSay.set_cmd_id(nextCmdId++);
    roomSay.set_room_id(1);
    roomSay.add_room_command()->MutableExtension(Command_RoomSay::ext)->set_message(longText);
    ASSERT_EQ(send(plain, roomSay), Response::RespOk);
    CommandContainer whisper;
    whisper.set_cmd_id(nextCmdId++);
    auto *message = whisper.add_session_command()->MutableExtension(Command_Message::ext);
    message->set_user_name("admin");
    message->set_message(longText);
    ASSERT_EQ(send(plain, whisper), Response::RespOk);
    ASSERT_EQ(admin.chat.size(), size_t(2));
    for (const std::string &text : admin.chat) {
        EXPECT_EQ(text.size(), size_t(0xfff));
    }
}

// #4682: neither a player's counters nor the kinds of counters on a card grow without end.
TEST_F(ServerInputValidationTest, CountersAreBounded)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    GameCommand create;
    create.MutableExtension(Command_CreateCounter::ext)->set_counter_name("c");
    Response::ResponseCode last = Response::RespOk;
    for (int i = 0; i < 150 && last == Response::RespOk; ++i) {
        last = gameCommand(plain, game, create);
    }
    EXPECT_EQ(last, Response::RespContextError);

    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(2);
    ASSERT_EQ(gameCommand(plain, game, draw), Response::RespOk);
    const auto &hand = game->getPlayer(plainSeat)->getZones().value(ZoneNames::HAND)->getCards();
    ASSERT_GE(hand.size(), 2);
    for (int id = 0; id < 150; ++id) {
        (void)hand.at(0)->setCounter(id, 1);
        (void)hand.at(1)->incrementCounter(id, 1);
    }
    EXPECT_EQ(hand.at(0)->getCounters().size(), 100);
    EXPECT_EQ(hand.at(1)->getCounters().size(), 100);
    EXPECT_TRUE(hand.at(0)->setCounter(0, 2)) << "a kind already there still changes";
}

// #4683: a change to a zone needs a started game and a player still in it.
TEST_F(ServerInputValidationTest, ZonePropertiesNeedALivePlayerInAStartedGame)
{
    login(judge, "judge");
    Server_Game *waiting = createGame(judge, 3);
    ASSERT_NE(waiting, nullptr);
    GameCommand reveal;
    auto *change = reveal.MutableExtension(Command_ChangeZoneProperties::ext);
    change->set_zone_name(ZoneNames::DECK);
    change->set_always_reveal_top_card(true);
    EXPECT_EQ(gameCommand(judge, waiting, reveal), Response::RespGameNotStarted);

    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(gameCommand(plain, game, concede), Response::RespOk);
    EXPECT_EQ(gameCommand(plain, game, reveal), Response::RespContextError);
}

// #4683: a force start from anyone but the host changes nothing.
TEST_F(ServerInputValidationTest, AForceStartFromAGuestDoesNotReadyThem)
{
    login(admin, "admin");
    login(plain, "plain");
    Server_Game *game = createGame(admin, 3);
    ASSERT_NE(game, nullptr);
    ASSERT_EQ(joinGame(plain, game), Response::RespOk);
    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
    ASSERT_EQ(gameCommand(plain, game, select), Response::RespOk);
    GameCommand force;
    auto *ready = force.MutableExtension(Command_ReadyStart::ext);
    ready->set_ready(true);
    ready->set_force_start(true);
    EXPECT_EQ(gameCommand(plain, game, force), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(game->getPlayer(ownPlayerId(game, "plain"))->getReadyStart());
}

// #4683: numbers out of range are refused.
TEST_F(ServerInputValidationTest, OutOfRangeNumbersAreRefused)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");

    GameCommand dump;
    auto *dumpZone = dump.MutableExtension(Command_DumpZone::ext);
    dumpZone->set_player_id(plainSeat);
    dumpZone->set_zone_name(ZoneNames::DECK);
    dumpZone->set_number_cards(-5);
    EXPECT_EQ(gameCommand(plain, game, dump), Response::RespContextError);

    GameCommand reveal;
    auto *revealCards = reveal.MutableExtension(Command_RevealCards::ext);
    revealCards->set_zone_name(ZoneNames::HAND);
    revealCards->set_top_cards(-5);
    EXPECT_EQ(gameCommand(plain, game, reveal), Response::RespContextError);

    GameCommand arrow;
    auto *createArrow = arrow.MutableExtension(Command_CreateArrow::ext);
    createArrow->set_start_player_id(plainSeat);
    createArrow->set_target_player_id(ownPlayerId(game, "admin"));
    createArrow->set_start_zone(ZoneNames::HAND);
    GameCommand drawOne;
    drawOne.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(gameCommand(plain, game, drawOne), Response::RespOk);
    createArrow->set_start_card_id(
        game->getPlayer(plainSeat)->getZones().value(ZoneNames::HAND)->getCards().first()->getId());
    for (const int phase : {-1, 12, 1000000}) {
        createArrow->set_delete_in_phase(phase);
        EXPECT_EQ(gameCommand(plain, game, arrow), Response::RespContextError) << phase;
    }

    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(0x80000000u);
    EXPECT_EQ(gameCommand(plain, game, draw), Response::RespContextError);

    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    const int phase = game->turn().getActivePhase();
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(plainSeat);
    judgeCmd->add_game_command()->MutableExtension(Command_SetActivePhase::ext)->set_phase(99);
    gameCommand(judge, game, wrapped);
    EXPECT_EQ(game->turn().getActivePhase(), phase);
}

TEST_F(ServerInputValidationTest, AHugeMulliganIsRefused)
{
    login(admin, "admin");
    login(plain, "plain");
    Server_Game *game = createGame(admin, 2);
    ASSERT_NE(game, nullptr);
    ASSERT_EQ(joinGame(plain, game), Response::RespOk);
    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    for (TestHandler *h : {&admin, &plain}) {
        ASSERT_EQ(gameCommand(*h, game, select), Response::RespOk);
        ASSERT_EQ(gameCommand(*h, game, ready), Response::RespOk);
    }
    startGame(game);
    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(0x80000000u);
    EXPECT_EQ(gameCommand(plain, game, mulligan), Response::RespContextError);
}

// CR 704.5a, #4683: the life counter cannot be deleted.
TEST_F(ServerInputValidationTest, TheLifeCounterCannotBeDeleted)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    Server_AbstractPlayer *seat = game->getPlayer(ownPlayerId(game, "plain"));
    auto *player = qobject_cast<Server_Player *>(seat);
    ASSERT_NE(player, nullptr);
    int life = -1;
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName() == "life") {
            life = counter->getId();
        }
    }
    ASSERT_NE(life, -1);
    GameCommand del;
    del.MutableExtension(Command_DelCounter::ext)->set_counter_id(life);
    EXPECT_EQ(gameCommand(plain, game, del), Response::RespContextError);
    EXPECT_TRUE(player->getCounters().contains(life));
}

// A seat corrects its own poison and life without a judge.
TEST_F(ServerInputValidationTest, ASeatLowersItsOwnPoisonAndAdjustsItsLife)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    auto *player = qobject_cast<Server_Player *>(game->getPlayer(ownPlayerId(game, "plain")));
    ASSERT_NE(player, nullptr);
    const int poison = player->getPoisonCounterId();
    int life = -1;
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName() == "life") {
            life = counter->getId();
        }
    }
    ASSERT_NE(life, -1);
    const auto add = [&](int counterId, int delta) {
        GameCommand command;
        command.MutableExtension(Command_IncCounter::ext)->set_counter_id(counterId);
        command.MutableExtension(Command_IncCounter::ext)->set_delta(delta);
        return gameCommand(plain, game, command);
    };

    ASSERT_EQ(add(poison, 3), Response::RespOk);
    EXPECT_EQ(add(poison, -1), Response::RespOk);
    EXPECT_EQ(player->getCounters().value(poison)->getCount(), 2);
    GameCommand zero;
    zero.MutableExtension(Command_SetCounter::ext)->set_counter_id(poison);
    zero.MutableExtension(Command_SetCounter::ext)->set_value(0);
    EXPECT_EQ(gameCommand(plain, game, zero), Response::RespOk);
    EXPECT_EQ(player->getCounters().value(poison)->getCount(), 0);

    const int startingLife = player->getCounters().value(life)->getCount();
    EXPECT_EQ(add(life, -5), Response::RespOk);
    EXPECT_EQ(add(life, 2), Response::RespOk);
    EXPECT_EQ(player->getCounters().value(life)->getCount(), startingLife - 3);
}

// #4683: showing a spectator cards never lets them move those cards.
TEST_F(ServerInputValidationTest, ARevealGivesNoWritePermissionToASpectator)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true), Response::RespOk);
    const int spectator = ownPlayerId(game, "judge");
    Server_CardZone *hand = game->getPlayer(ownPlayerId(game, "plain"))->getZones().value(ZoneNames::HAND);
    GameCommand reveal;
    auto *cards = reveal.MutableExtension(Command_RevealCards::ext);
    cards->set_zone_name(ZoneNames::HAND);
    cards->set_grant_write_access(true);
    ASSERT_EQ(gameCommand(plain, game, reveal), Response::RespOk);
    EXPECT_FALSE(hand->getPlayersWithWritePermission().contains(spectator));
    EXPECT_TRUE(hand->getPlayersWithWritePermission().contains(ownPlayerId(game, "admin")));
    cards->set_player_id(spectator); // a spectator is no recipient at all
    EXPECT_EQ(gameCommand(plain, game, reveal), Response::RespNameNotFound);
    EXPECT_FALSE(hand->getPlayersWithWritePermission().contains(spectator));
}

// CR 724, CR 725, CR 702.131, #4680: designations are not for any seat to hand out.
TEST_F(ServerInputValidationTest, AnotherSeatCannotHandOutDesignations)
{
    Server_Game *game = startThreeSeatGame(false, true);
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    int other = -1;
    for (const char *name : {"admin", "plain", "other-admin"}) {
        if (ownPlayerId(game, name) != active) {
            other = ownPlayerId(game, name);
            break;
        }
    }
    const auto set = [&](int by, Command_SetDesignation::Designation which, int target) {
        GameCommand command;
        auto *designation = command.MutableExtension(Command_SetDesignation::ext);
        designation->set_designation(which);
        designation->set_player_id(target);
        return gameCommand(handlerFor(game, by), game, command);
    };
    EXPECT_EQ(set(other, Command_SetDesignation::MONARCH, other), Response::RespContextError);
    EXPECT_EQ(set(other, Command_SetDesignation::INITIATIVE, other), Response::RespContextError);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);

    // The active player moves them, and the holder can then pass theirs on.
    EXPECT_EQ(set(active, Command_SetDesignation::MONARCH, other), Response::RespOk);
    EXPECT_EQ(set(other, Command_SetDesignation::MONARCH, active), Response::RespOk);
}

// CR 724, CR 725: with automation off a player records their own card making them the monarch, or taking the
// initiative, while it resolves on top of the stack.
TEST_F(ServerInputValidationTest, AResolvingCardsControllerTakesADesignation)
{
    Server_Game *game = startThreeSeatGame(false, true);
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    QList<int> waiting;
    for (const char *name : {"admin", "plain", "other-admin"}) {
        if (ownPlayerId(game, name) != active) {
            waiting << ownPlayerId(game, name);
        }
    }
    const auto putOnStack = [&](int seat) {
        GameCommand draw;
        draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
        ASSERT_EQ(gameCommand(handlerFor(game, seat), game, draw), Response::RespOk);
        auto &zones = game->getPlayer(seat)->getZones();
        GameCommand move;
        auto *moveCard = move.MutableExtension(Command_MoveCard::ext);
        moveCard->set_start_player_id(seat);
        moveCard->set_start_zone(ZoneNames::HAND);
        moveCard->mutable_cards_to_move()->add_card()->set_card_id(
            zones.value(ZoneNames::HAND)->getCards().first()->getId());
        moveCard->set_target_player_id(seat);
        moveCard->set_target_zone(ZoneNames::STACK);
        ASSERT_EQ(gameCommand(handlerFor(game, seat), game, move), Response::RespOk);
    };
    const auto set = [&](int by, Command_SetDesignation::Designation which, int target) {
        GameCommand command;
        auto *designation = command.MutableExtension(Command_SetDesignation::ext);
        designation->set_designation(which);
        designation->set_player_id(target);
        return gameCommand(handlerFor(game, by), game, command);
    };
    putOnStack(waiting[0]);
    EXPECT_EQ(set(waiting[0], Command_SetDesignation::MONARCH, waiting[1]), Response::RespContextError);
    EXPECT_EQ(set(waiting[0], Command_SetDesignation::MONARCH, waiting[0]), Response::RespOk);
    EXPECT_EQ(set(waiting[0], Command_SetDesignation::INITIATIVE, waiting[0]), Response::RespOk);
    // Another card on top: the one below is not resolving.
    putOnStack(waiting[1]);
    ASSERT_EQ(set(waiting[1], Command_SetDesignation::MONARCH, waiting[1]), Response::RespOk);
    EXPECT_EQ(set(waiting[0], Command_SetDesignation::MONARCH, waiting[0]), Response::RespContextError);
}

TEST_F(ServerInputValidationTest, AutomatedGameBlocksClaimingDesignationsFromTheStack)
{
    server.hasLibrary = true;
    server.library.addScript("forest", "Name:Forest\nManaCost:0\nTypes:Instant\nA:SP$ GainLife | Defined$ You | "
                                       "LifeAmount$ 1 | SpellDescription$ gain\n");
    Server_Game *game = startThreeSeatGame(true, true);
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    int waiting = -1;
    for (const char *name : {"admin", "plain", "other-admin"}) {
        if (ownPlayerId(game, name) != active) {
            waiting = ownPlayerId(game, name);
            break;
        }
    }
    ASSERT_NE(waiting, -1);

    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(gameCommand(handlerFor(game, waiting), game, draw), Response::RespOk);
    auto &zones = game->getPlayer(waiting)->getZones();
    GameCommand move;
    auto *moveCard = move.MutableExtension(Command_MoveCard::ext);
    moveCard->set_start_player_id(waiting);
    moveCard->set_start_zone(ZoneNames::HAND);
    moveCard->mutable_cards_to_move()->add_card()->set_card_id(
        zones.value(ZoneNames::HAND)->getCards().first()->getId());
    moveCard->set_target_player_id(waiting);
    moveCard->set_target_zone(ZoneNames::STACK);
    ASSERT_EQ(gameCommand(handlerFor(game, waiting), game, move), Response::RespOk);

    const auto set = [&](int by, Command_SetDesignation::Designation which, int target) {
        GameCommand command;
        auto *designation = command.MutableExtension(Command_SetDesignation::ext);
        designation->set_designation(which);
        designation->set_player_id(target);
        return gameCommand(handlerFor(game, by), game, command);
    };
    EXPECT_EQ(set(waiting, Command_SetDesignation::MONARCH, waiting), Response::RespContextError);
    EXPECT_EQ(set(waiting, Command_SetDesignation::INITIATIVE, waiting), Response::RespContextError);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), -1);
    EXPECT_EQ(set(active, Command_SetDesignation::MONARCH, active), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), active);
}

TEST_F(ServerInputValidationTest, TheCitysBlessingIsAPlayersOwn)
{
    Server_Game *game = startThreeSeatGame(false, true);
    ASSERT_NE(game, nullptr);
    GameCommand command;
    auto *designation = command.MutableExtension(Command_SetDesignation::ext);
    designation->set_designation(Command_SetDesignation::CITYS_BLESSING);
    designation->set_player_id(ownPlayerId(game, "admin"));
    EXPECT_EQ(gameCommand(plain, game, command), Response::RespContextError);
    designation->set_player_id(ownPlayerId(game, "plain"));
    EXPECT_EQ(gameCommand(plain, game, command), Response::RespOk);
}

// #4680: with the rules on, only the active player turns the turn order round.
TEST_F(ServerInputValidationTest, AnotherSeatCannotReverseTheTurnOrder)
{
    Server_Game *game = startThreeSeatGame(false, true);
    ASSERT_NE(game, nullptr);
    const int active = game->turn().getActivePlayer();
    GameCommand reverse;
    reverse.MutableExtension(Command_ReverseTurn::ext);
    for (const char *name : {"admin", "plain", "other-admin"}) {
        const int seat = ownPlayerId(game, name);
        if (seat != active) {
            EXPECT_EQ(gameCommand(handlerFor(game, seat), game, reverse), Response::RespContextError) << name;
        }
    }
    EXPECT_EQ(gameCommand(handlerFor(game, active), game, reverse), Response::RespOk);
}

// CR 405.5, CR 608.1, #4680: the top of the stack resolves first.
TEST_F(ServerInputValidationTest, OnlyTheTopOfTheStackResolves)
{
    server.hasLibrary = true;
    server.library.addScript("forest", "Name:Forest\nManaCost:0\nTypes:Instant\nA:SP$ GainLife | Defined$ You | "
                                       "LifeAmount$ 1 | SpellDescription$ gain\n");
    Server_Game *game = startThreeSeatGame(true);
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    auto &zones = game->getPlayer(plainSeat)->getZones();
    QList<int> ids;
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(2);
    ASSERT_EQ(gameCommand(plain, game, draw), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        const int id = zones.value(ZoneNames::HAND)->getCards().first()->getId();
        GameCommand move;
        auto *moveCard = move.MutableExtension(Command_MoveCard::ext);
        moveCard->set_start_player_id(plainSeat);
        moveCard->set_start_zone(ZoneNames::HAND);
        moveCard->mutable_cards_to_move()->add_card()->set_card_id(id);
        moveCard->set_target_player_id(plainSeat);
        moveCard->set_target_zone(ZoneNames::STACK);
        ASSERT_EQ(gameCommand(plain, game, move), Response::RespOk);
        ids << zones.value(ZoneNames::STACK)->getCards().last()->getId();
    }
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(ids.first());
    EXPECT_EQ(gameCommand(plain, game, resolve), Response::RespContextError);
    EXPECT_EQ(zones.value(ZoneNames::STACK)->getCards().size(), 2);
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(ids.last());
    EXPECT_EQ(gameCommand(plain, game, resolve), Response::RespOk);
    EXPECT_EQ(zones.value(ZoneNames::STACK)->getCards().size(), 1);
}

// #4683: a player who conceded resolves nothing, not even for somebody else.
TEST_F(ServerInputValidationTest, AConcededPlayerResolvesNothingForAnother)
{
    server.hasLibrary = true;
    Server_Game *game = startThreeSeatGame(true);
    ASSERT_NE(game, nullptr);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(gameCommand(plain, game, concede), Response::RespOk);
    GameCommand resolve;
    auto *card = resolve.MutableExtension(Command_ResolveCard::ext);
    card->set_card_id(0);
    card->set_player_id(ownPlayerId(game, "admin"));
    EXPECT_EQ(gameCommand(plain, game, resolve), Response::RespContextError);
}

TEST_F(ServerInputValidationTest, AContainerWithTooManyCommandsRunsNone)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    CommandContainer cont;
    cont.set_cmd_id(nextCmdId++);
    cont.set_game_id(game->getGameId());
    for (int i = 0; i <= Server_AbstractParticipant::MaxGameCommandsPerContainer; ++i) {
        cont.add_game_command()->MutableExtension(Command_GameSay::ext)->set_message("x");
    }
    admin.gameEvents.clear();
    EXPECT_EQ(send(plain, cont), Response::RespInvalidCommand);
    EXPECT_EQ(countEvents(admin, plainSeat, Event_GameSay::ext.number()), 0);

    // At the limit it runs.
    cont.mutable_game_command()->RemoveLast();
    EXPECT_EQ(send(plain, cont), Response::RespOk);
    EXPECT_EQ(countEvents(admin, plainSeat, Event_GameSay::ext.number()),
              Server_AbstractParticipant::MaxGameCommandsPerContainer);
}

TEST_F(ServerInputValidationTest, AJudgeCommandWithTooManyCommandsRunsNone)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int plainSeat = ownPlayerId(game, "plain");
    login(judge, "judge");
    ASSERT_EQ(joinGame(judge, game, true, true), Response::RespOk);
    GameCommand wrapped;
    auto *judgeCmd = wrapped.MutableExtension(Command_Judge::ext);
    judgeCmd->set_target_id(plainSeat);
    for (int i = 0; i <= Server_AbstractParticipant::MaxGameCommandsPerContainer; ++i) {
        judgeCmd->add_game_command()->MutableExtension(Command_GameSay::ext)->set_message("x");
    }
    admin.gameEvents.clear();
    EXPECT_EQ(gameCommand(judge, game, wrapped), Response::RespInvalidCommand);
    EXPECT_EQ(countEvents(admin, plainSeat, Event_GameSay::ext.number()), 0);
}

} // namespace

// #4188: Gisela, played by hand from the stack for a test player's seat, doubles and halves combat damage. The commands
// are those of the reported game; the creatures around her have no abilities of their own and their final P/T.
TEST_F(TestPlayersTest, GiselaChangesCombatDamageForATestPlayersSeat)
{
    server.hasLibrary = true;
    server.library.addScript(
        "gisela", "Name:Gisela, Blade of Goldnight\nManaCost:4 R W W\nTypes:Legendary Creature Angel\nPT:5/5\n"
                  "K:Flying\nK:First Strike\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ "
                  "Opponent,Permanent.OppCtrl | ReplaceWith$ DmgTwice | Description$ double\n"
                  "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                  "SVar:X:ReplaceCount$DamageAmount/Twice\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ "
                  "DBReplace | PreventionEffect$ True | Description$ half\n"
                  "SVar:DBReplace:DB$ ReplaceDamage | Amount$ ShieldAmount\n"
                  "SVar:ShieldAmount:ReplaceCount$DamageAmount/HalfUp\n");
    server.library.addScript("obeka", "Name:Test Obeka\nManaCost:1\nTypes:Creature Ogre\nPT:4/7\nK:Menace\n");
    server.library.addScript("adventurer", "Name:Test Adventurer\nManaCost:1\nTypes:Creature Elf\nPT:4/4\n");
    server.library.addScript("prophet", "Name:Test Prophet\nManaCost:1\nTypes:Creature Vampire\nPT:5/7\nK:Flying\n");
    server.library.addScript("squire", "Name:Test Squire\nManaCost:1\nTypes:Creature Human\nPT:5/5\n");
    server.library.addScript("bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n");
    server.library.addScript(
        "assassin", "Name:Test Assassin\nManaCost:1\nTypes:Creature Assassin\nPT:1/1\nK:Deathtouch\nK:Haste\n");

    login(admin, "admin");
    Server_Game *game = createGame(admin, 2, true);
    ASSERT_NE(game, nullptr);
    const int me = ownPlayerId(game, "admin");
    GameCommand select;
    select.MutableExtension(Command_DeckSelect::ext)->set_deck_id(kGiselaDeckId);
    ASSERT_EQ(gameCommand(admin, game, select), Response::RespOk);
    ASSERT_EQ(addTestPlayer(admin, game, kGiselaDeckId, "Marchy March"), Response::RespOk);
    const int test = addedPlayerId(admin);
    GameCommand ready;
    ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
    ASSERT_EQ(gameCommand(admin, game, ready), Response::RespOk);
    startGame(game);
    ASSERT_TRUE(game->getGameStarted());
    ASSERT_EQ(keep(admin, game), Response::RespOk);
    ASSERT_EQ(keep(admin, game, test), Response::RespOk);

    const auto seat = [&](int id) { return qobject_cast<Server_Player *>(game->getPlayer(id)); };
    ASSERT_NE(seat(me), nullptr);
    ASSERT_NE(seat(test), nullptr);
    const auto life = [&](int id) { return seat(id)->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const auto zoneOf = [](const Server_Card *card) { return card->getZone()->getName().toStdString(); };
    // From the library, or from the opening hand when the card was dealt there.
    const auto put = [&](int id, const QString &name, const char *zone) -> Server_Card * {
        Server_CardZone *target = seat(id)->getZones().value(zone);
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            Server_CardZone *start = seat(id)->getZones().value(from);
            const QList<Server_Card *> cards = start->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                Server_Card *card = cards[i];
                if (card->getName() != name) {
                    continue;
                }
                if (start != target) {
                    CardToMove move;
                    move.set_card_id(start->getName() == ZoneNames::DECK ? i : card->getId()); // a library: by position
                    GameEventStorage ges;
                    EXPECT_EQ(seat(id)->moveCard(ges, start, {&move}, target, 0, 0), Response::RespOk);
                }
                return card;
            }
        }
        return nullptr;
    };
    const auto move = [&](int id, const Server_Card *card, const char *from, const char *to, const char *pt) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(id);
        cmd->set_start_zone(from);
        auto *moved = cmd->mutable_cards_to_move()->add_card();
        moved->set_card_id(card->getId());
        if (pt) {
            moved->set_pt(pt);
        }
        cmd->set_target_player_id(id);
        cmd->set_target_zone(to);
        cmd->set_x(-1);
        cmd->set_y(0);
        cmd->set_is_reversed(false);
        return gameCommand(admin, game, command, id);
    };
    const auto phase = [&](int id, int number) {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(number);
        return gameCommand(admin, game, command, id);
    };
    const auto nextTurn = [&]() {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return gameCommand(admin, game, command, game->turn().getActivePlayer());
    };
    const auto attack = [&](int id, const Server_Card *card, int defender) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(defender);
        cmd->set_defender_card_id(-1);
        cmd->set_force(false);
        return gameCommand(admin, game, command, id);
    };
    const auto block = [&](int id, const Server_Card *card, int attacker, const Server_Card *attacking) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_DeclareBlocker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_attacker_player_id(attacker);
        cmd->set_attacker_card_id(attacking->getId());
        cmd->set_force(false);
        return gameCommand(admin, game, command, id);
    };
    const auto confirm = [&](int id, Command_ConfirmCombat::Step step) {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ConfirmCombat::ext);
        cmd->set_step(step);
        cmd->set_unconfirm(false);
        return gameCommand(admin, game, command, id);
    };
    const auto deal = [&](int id, bool preview) {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext)->set_preview(preview);
        return gameCommand(admin, game, command, id);
    };
    const auto lastNotice = [&]() {
        std::string text;
        for (const GameEventContainer &cont : admin.gameEvents) {
            for (const GameEvent &event : cont.event_list()) {
                if (event.HasExtension(Event_GameLogNotice::ext)) {
                    text = event.GetExtension(Event_GameLogNotice::ext).reason();
                }
            }
        }
        return text;
    };

    Server_Card *obeka = put(me, "Test Obeka", ZoneNames::TABLE);
    Server_Card *adventurer = put(me, "Test Adventurer", ZoneNames::TABLE);
    Server_Card *prophet = put(me, "Test Prophet", ZoneNames::TABLE);
    Server_Card *squire = put(test, "Test Squire", ZoneNames::TABLE);
    Server_Card *bear = put(test, "Test Bear", ZoneNames::TABLE);
    Server_Card *assassin = put(test, "Test Assassin", ZoneNames::TABLE);
    Server_Card *gisela = put(test, "Gisela, Blade of Goldnight", ZoneNames::HAND);
    for (const Server_Card *card : {obeka, adventurer, prophet, squire, bear, assassin, gisela}) {
        ASSERT_NE(card, nullptr);
    }
    // On to a turn of the test player's that starts with the creatures already there.
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(nextTurn(), Response::RespOk);
    if (game->turn().getActivePlayer() != test) {
        ASSERT_EQ(nextTurn(), Response::RespOk);
    }
    ASSERT_EQ(game->turn().getActivePlayer(), test);

    // 21:02:23: hand -> stack, paid for, stack -> battlefield with her P/T; never resolved.
    ASSERT_EQ(phase(test, 3), Response::RespOk);
    for (const auto &[counter, amount] : {std::pair{1, 2}, std::pair{4, 5}}) { // {W}{W} and five {R}
        GameCommand mana;
        mana.MutableExtension(Command_IncCounter::ext)->set_counter_id(counter);
        mana.MutableExtension(Command_IncCounter::ext)->set_delta(amount);
        ASSERT_EQ(gameCommand(admin, game, mana, test), Response::RespOk);
    }
    ASSERT_EQ(move(test, gisela, ZoneNames::HAND, ZoneNames::STACK, nullptr), Response::RespOk);
    GameCommand pay;
    pay.MutableExtension(Command_PayCost::ext)->set_card_id(gisela->getId());
    pay.MutableExtension(Command_PayCost::ext)->set_understands_restriction_refusal(true);
    ASSERT_EQ(gameCommand(admin, game, pay, test), Response::RespOk) << lastNotice();
    ASSERT_EQ(move(test, gisela, ZoneNames::STACK, ZoneNames::TABLE, "5/5"), Response::RespOk);
    ASSERT_EQ(zoneOf(gisela), ZoneNames::TABLE);

    // 21:02:47: her controller attacks with three others; the 5/5 is blocked by a 4/4.
    ASSERT_EQ(phase(test, 4), Response::RespOk);
    ASSERT_EQ(phase(test, 5), Response::RespOk);
    for (const Server_Card *card : {bear, squire, assassin}) {
        ASSERT_EQ(attack(test, card, me), Response::RespOk) << lastNotice();
        ASSERT_EQ(attack(test, card, me), Response::RespOk) << lastNotice();
    }
    ASSERT_EQ(confirm(test, Command_ConfirmCombat::ATTACKERS), Response::RespOk) << lastNotice();
    ASSERT_EQ(block(me, adventurer, test, squire), Response::RespOk) << lastNotice();
    ASSERT_EQ(block(me, adventurer, test, squire), Response::RespOk) << lastNotice();
    ASSERT_EQ(confirm(me, Command_ConfirmCombat::BLOCKERS), Response::RespOk) << lastNotice();
    ASSERT_EQ(deal(test, true), Response::RespOk);
    ASSERT_EQ(deal(test, false), Response::RespOk) << lastNotice();
    EXPECT_EQ(life(me), 40 - 2 * (2 + 1)) << lastNotice();
    EXPECT_EQ(zoneOf(adventurer), ZoneNames::GRAVE) << lastNotice();
    EXPECT_EQ(zoneOf(squire), ZoneNames::TABLE) << lastNotice();
    EXPECT_EQ(squire->getDamage(), 2) << lastNotice();

    // 21:07: back to hand (Cyclonic Rift in the game, by hand here). 21:11:24: played again without paying.
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(move(test, gisela, ZoneNames::TABLE, ZoneNames::HAND, nullptr), Response::RespOk);
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), test);
    ASSERT_EQ(phase(test, 3), Response::RespOk);
    ASSERT_EQ(move(test, gisela, ZoneNames::HAND, ZoneNames::STACK, nullptr), Response::RespOk);
    ASSERT_EQ(move(test, gisela, ZoneNames::STACK, ZoneNames::TABLE, "5/5"), Response::RespOk);
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), me);

    // 21:12:05: the other player attacks with the 4/7 and the flier, which Gisela blocks.
    ASSERT_EQ(phase(me, 4), Response::RespOk);
    ASSERT_EQ(phase(me, 5), Response::RespOk);
    ASSERT_EQ(attack(me, obeka, test), Response::RespOk) << lastNotice();
    ASSERT_EQ(attack(me, prophet, test), Response::RespOk) << lastNotice();
    ASSERT_EQ(confirm(me, Command_ConfirmCombat::ATTACKERS), Response::RespOk) << lastNotice();
    ASSERT_EQ(block(test, gisela, me, prophet), Response::RespOk) << lastNotice();
    ASSERT_EQ(block(test, gisela, me, prophet), Response::RespOk) << lastNotice();
    ASSERT_EQ(confirm(test, Command_ConfirmCombat::BLOCKERS), Response::RespOk) << lastNotice();
    ASSERT_EQ(deal(me, true), Response::RespOk);
    ASSERT_EQ(deal(me, false), Response::RespOk) << lastNotice();
    // Only her first-strike damage so far, where the reported game stopped: 10 kills the 5/7.
    EXPECT_EQ(zoneOf(prophet), ZoneNames::GRAVE) << lastNotice();
    EXPECT_EQ(zoneOf(gisela), ZoneNames::TABLE) << lastNotice();
    EXPECT_EQ(life(test), 40);
    // The regular damage: the 4/7's 4 is halved.
    ASSERT_EQ(deal(me, false), Response::RespOk) << lastNotice();
    EXPECT_EQ(life(test), 38) << lastNotice();
    EXPECT_EQ(gisela->getDamage(), 0);
}
