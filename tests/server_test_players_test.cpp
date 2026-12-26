/** @file server_test_players_test.cpp
 *  @brief Admin-only test players (#2325): gating, adding and removing, acting as a test player, routing its private
 *  events to the controlling admin, and a 3-player game with two test players reaching turn 2.
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_test_player.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_join.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response_add_test_player.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/zone_names.h>
#include <string>
#include <vector>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

constexpr int kAdminId = 1;
constexpr int kPlainId = 2;
constexpr int kOtherAdminId = 3;
constexpr int kJudgeId = 4;
constexpr int kAdminDeckId = 7;

QString deckText()
{
    DeckList deck;
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native();
}

/// The admin owns saved deck 7; every other (deck, user) pair is refused the way the SQL database refuses it.
class DeckDatabase : public Servatrice_InMemoryDatabaseInterface
{
public:
    QList<int> deckOwnersAsked;
    QSet<QString> storedPlayers;
    bool stored = false;

    bool userExists(const QString &user) override
    {
        return user == "admin" || user == "plain" || user == "other-admin" || user == "judge";
    }

    DeckList *getDeckFromDatabase(int deckId, int userId) override
    {
        deckOwnersAsked.append(userId);
        if (deckId != kAdminDeckId || userId != kAdminId) {
            throw Response::RespNameNotFound;
        }
        return new DeckList(deckText());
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
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
    bool getAllowTestPlayers() const override
    {
        return allowTestPlayers;
    }
    bool allowTestPlayers = true;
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

protected:
    void transmitProtocolItem(const ServerMessage &item) override
    {
        if (item.message_type() == ServerMessage::RESPONSE) {
            lastResponse = item.response();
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
        cont.add_session_command()->MutableExtension(Command_Login::ext)->set_user_name(name);
        ASSERT_EQ(send(h, cont), Response::RespOk);

        CommandContainer joinRoom;
        joinRoom.set_cmd_id(nextCmdId++);
        joinRoom.add_session_command()->MutableExtension(Command_JoinRoom::ext)->set_room_id(1);
        ASSERT_EQ(send(h, joinRoom), Response::RespOk);
    }

    Server_Game *createGame(TestHandler &h, int maxPlayers)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        cont.set_room_id(1);
        Command_CreateGame cmd;
        cmd.set_description("g");
        cmd.set_max_players(maxPlayers);
        cmd.set_spectators_allowed(true);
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

    // The admin draws for a test player and sees the card; the spectator sees only that a card was drawn.
    admin.gameEvents.clear();
    plain.gameEvents.clear();
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    ASSERT_EQ(gameCommand(admin, game, draw, firstTest), Response::RespOk);
    EXPECT_EQ(drawnCardsSeen(admin), 1);
    EXPECT_EQ(drawnCardsSeen(plain), 0);

    // An opening hand can still be mulliganed.
    GameCommand mulligan;
    mulligan.MutableExtension(Command_Mulligan::ext)->set_number(6);
    ASSERT_EQ(gameCommand(admin, game, mulligan, firstTest), Response::RespOk);
    EXPECT_EQ(game->getPlayer(firstTest)->getZones().value(ZoneNames::HAND)->getCards().size(), 6);

    // Pass turns, each by the seat whose turn it is, until turn 2.
    for (int guard = 0; guard < 10 && game->getTurnNumber() < 2; ++guard) {
        const int active = game->getActivePlayer();
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        const int acting = (active < 0 || active == adminSeat) ? -1 : active;
        ASSERT_EQ(gameCommand(admin, game, next, acting), Response::RespOk);
    }
    EXPECT_GE(game->getTurnNumber(), 2);
    EXPECT_TRUE(game->getActivePlayer() == adminSeat || game->getActivePlayer() == firstTest ||
                game->getActivePlayer() == secondTest);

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

    for (int guard = 0; guard < 10 && game->getActivePlayer() != testId; ++guard) {
        const int active = game->getActivePlayer();
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        TestHandler &sender = active == plainSeat ? plain : (active == otherSeat ? otherAdmin : admin);
        ASSERT_EQ(gameCommand(sender, game, next), Response::RespOk);
    }
    ASSERT_EQ(game->getActivePlayer(), testId);

    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ASSERT_EQ(gameCommand(admin, game, leave), Response::RespOk);
    EXPECT_EQ(game->getPlayer(testId), nullptr);
    EXPECT_EQ(game->getPlayer(adminSeat), nullptr);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_TRUE(game->getActivePlayer() == plainSeat || game->getActivePlayer() == otherSeat);
}

} // namespace
