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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_mulligan.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_test_player.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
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
#include <libcockatrice/rules/card_script_library.h>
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

    Server_Game *createGame(TestHandler &h, int maxPlayers, bool automated = false)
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
    ASSERT_EQ(keep(admin, game), Response::RespOk);
    ASSERT_EQ(keep(admin, game, testId), Response::RespOk);
    ASSERT_EQ(keep(plain, game), Response::RespOk);
    ASSERT_EQ(keep(otherAdmin, game), Response::RespOk);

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

// #4662: server checks on what a client sends, on a started three-seat game. The game goes on after one seat leaves.
class ServerInputValidationTest : public TestPlayersTest
{
protected:
    Server_Game *startThreeSeatGame()
    {
        login(admin, "admin");
        login(plain, "plain");
        login(otherAdmin, "other-admin");
        Server_Game *game = createGame(admin, 3);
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
    const int active = game->getActivePlayer();
    const int turn = game->getTurnNumber();
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    for (const char *name : {"admin", "plain", "other-admin"}) {
        const int seat = ownPlayerId(game, name);
        if (seat == active) {
            continue;
        }
        EXPECT_EQ(gameCommand(handlerFor(game, seat), game, next), Response::RespContextError) << name;
        EXPECT_EQ(game->getActivePlayer(), active) << name;
        EXPECT_EQ(game->getTurnNumber(), turn) << name;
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
    EXPECT_NE(game->getActivePlayer(), active);

    // The active player passes their own.
    const int nowActive = game->getActivePlayer();
    EXPECT_EQ(gameCommand(handlerFor(game, nowActive), game, next), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), nowActive);
}

// A player who drops keeps their seat with no client; the others can still pass that turn and play on.
TEST_F(ServerInputValidationTest, AnotherSeatPassesTheTurnOfAPlayerWhoDropped)
{
    Server_Game *game = startThreeSeatGame();
    ASSERT_NE(game, nullptr);
    const int active = game->getActivePlayer();
    const int turn = game->getTurnNumber();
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
    EXPECT_NE(game->getActivePlayer(), active);
    EXPECT_GT(game->getTurnNumber(), turn);

    // The new active player is connected: the third seat still can't pass for them.
    const int nowActive = game->getActivePlayer();
    for (const char *name : {"admin", "plain", "other-admin"}) {
        const int seat = ownPlayerId(game, name);
        if (seat == active || seat == nowActive) {
            continue;
        }
        EXPECT_EQ(gameCommand(handlerFor(game, seat), game, next), Response::RespContextError) << name;
        EXPECT_EQ(game->getActivePlayer(), nowActive) << name;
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

TEST_F(ServerInputValidationTest, CommandsAJudgeSendsForASeatTheyRemovedDoNotRun)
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
    gameCommand(judge, game, wrapped);

    EXPECT_EQ(game->getPlayer(plainSeat), nullptr);
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_EQ(countEvents(admin, plainSeat, Event_DrawCards::ext.number()), 0);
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
        return gameCommand(admin, game, command, game->getActivePlayer());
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
    if (game->getActivePlayer() != test) {
        ASSERT_EQ(nextTurn(), Response::RespOk);
    }
    ASSERT_EQ(game->getActivePlayer(), test);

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
    ASSERT_EQ(game->getActivePlayer(), test);
    ASSERT_EQ(phase(test, 3), Response::RespOk);
    ASSERT_EQ(move(test, gisela, ZoneNames::HAND, ZoneNames::STACK, nullptr), Response::RespOk);
    ASSERT_EQ(move(test, gisela, ZoneNames::STACK, ZoneNames::TABLE, "5/5"), Response::RespOk);
    ASSERT_EQ(nextTurn(), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), me);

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
