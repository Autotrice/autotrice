/** @file t8_724_control_player_test.cpp
 *  @brief ControlPlayer (CR 722): a player controls another player's next turn. The controller acts for that seat with
 *         CommandContainer.acting_player_id and sees what it sees; the controlled player makes no game decisions.
 *         Loads the real Forge scripts from FORGE_CARDSFOLDER (skipped without it).
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QFile>
#include <QMetaObject>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

QString deckText()
{
    DeckList deck;
    deck.addCard("Worst Fears", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Swamp", "side");
    return deck.writeToString_Native();
}

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int /*max*/) override
    {
        return static_cast<unsigned int>(min);
    }
};

class ScriptedServer : public Server
{
public:
    rules::CardScriptLibrary library;
    explicit ScriptedServer(Server_DatabaseInterface *db)
    {
        setDatabaseInterface(db);
    }
    void insertRoom(Server_Room *newRoom)
    {
        addRoom(newRoom);
    }
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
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

class ControlPlayerTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    Servatrice_InMemoryDatabaseInterface db;
    ScriptedServer server{&db};
    Server_Room *room = nullptr;
    Server_Game *game = nullptr;
    int nextCmdId = 1;
    TestHandler alice{&server, &db};
    TestHandler bob{&server, &db};
    Server_Player *players[2] = {};

    void SetUp() override
    {
        if (realScript("w/worst_fears.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        rng = &testRng;
        server.library.addScript("w/worst_fears.txt", realScript("w/worst_fears.txt"));
        server.library.addScript("f/forest.txt", "Name:Forest\nTypes:Basic Land Forest\n");
        addUser("alice", 1);
        addUser("bob", 2);
        db.setAuthenticationResult(PasswordRight);
        room = new Server_Room(1, 1000, "test room", "", "", "", false, "Welcome", QStringList(), &server);
        server.insertRoom(room);
    }

    void TearDown() override
    {
        delete room;
        room = nullptr;
        rng = nullptr;
    }

    void addUser(const char *name, int id)
    {
        ServerInfo_User user;
        user.set_name(name);
        user.set_user_level(ServerInfo_User::IsUser | ServerInfo_User::IsRegistered);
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

    /// @p acting is the seat the command is sent for, -1 for the sender's own.
    Response::ResponseCode command(TestHandler &h, const GameCommand &cmd, int acting = -1)
    {
        CommandContainer cont;
        cont.set_cmd_id(nextCmdId++);
        cont.set_game_id(game->getGameId());
        if (acting >= 0) {
            cont.set_acting_player_id(acting);
        }
        cont.add_game_command()->CopyFrom(cmd);
        return send(h, cont);
    }

    void startGame()
    {
        login(alice, "alice");
        login(bob, "bob");
        CommandContainer create;
        create.set_cmd_id(nextCmdId++);
        create.set_room_id(1);
        auto *cmd = create.add_room_command()->MutableExtension(Command_CreateGame::ext);
        cmd->set_description("g");
        cmd->set_max_players(2);
        cmd->set_automate_card_effects(true);
        ASSERT_EQ(send(alice, create), Response::RespOk);
        game = room->getGames().values().first();
        CommandContainer join;
        join.set_cmd_id(nextCmdId++);
        join.set_room_id(1);
        join.add_room_command()->MutableExtension(Command_JoinGame::ext)->set_game_id(game->getGameId());
        ASSERT_EQ(send(bob, join), Response::RespOk);
        for (TestHandler *h : {&alice, &bob}) {
            GameCommand deck;
            deck.MutableExtension(Command_DeckSelect::ext)->set_deck(deckText().toStdString());
            ASSERT_EQ(command(*h, deck), Response::RespOk);
            GameCommand ready;
            ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
            ASSERT_EQ(command(*h, ready), Response::RespOk);
        }
        // The server queues the start on the event loop; there is none here.
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        const int first = game->getActivePlayer();
        for (Server_AbstractParticipant *participant : game->getParticipants()) {
            players[participant->getPlayerId() == first ? 0 : 1] = qobject_cast<Server_Player *>(participant);
        }
        // players[0] takes the first turn; make that alice for the handlers below.
        ASSERT_EQ(players[0]->getUserInfo()->name(), "alice");
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Alice casts Worst Fears at bob and resolves it.
    void castWorstFears()
    {
        Server_Card *spell = nullptr;
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size() && !spell; ++i) {
                if (cards[i]->getName() == "Worst Fears") {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::STACK), 0, 0),
                              Response::RespOk);
                    spell = zone(players[0], ZoneNames::STACK)->getCards().first();
                }
            }
        }
        ASSERT_NE(spell, nullptr);
        GameCommand arrow;
        auto *arrowCmd = arrow.MutableExtension(Command_CreateArrow::ext);
        arrowCmd->set_start_player_id(players[0]->getPlayerId());
        arrowCmd->set_start_zone(ZoneNames::STACK);
        arrowCmd->set_start_card_id(spell->getId());
        arrowCmd->set_target_player_id(players[1]->getPlayerId());
        ASSERT_EQ(command(alice, arrow), Response::RespOk);
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ASSERT_EQ(command(alice, resolve), Response::RespOk);
        ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    }

    static GameCommand nextTurn()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_NextTurn::ext);
        return cmd;
    }
    static GameCommand draw()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_DrawCards::ext)->set_number(1);
        return cmd;
    }
    static GameCommand say()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_GameSay::ext)->set_message("hi");
        return cmd;
    }

    /// Whether @p viewer is told the names of the cards in @p owner's @p zoneName.
    bool sees(Server_Player *viewer, Server_Player *owner, const char *zoneName)
    {
        ServerInfo_Zone info;
        zone(owner, zoneName)->getInfo(&info, viewer, false);
        return info.card_list_size() > 0 && !info.card_list(0).name().empty();
    }
};

TEST(ControlPlayerSupport, RealScripts)
{
    if (realScript("w/worst_fears.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
    }
    const auto reasonsOf = [](const QString &path) {
        rules::CardScriptLibrary library;
        library.addScript(path, realScript(path));
        const QString name = realScript(path).section(QLatin1Char('\n'), 0, 0).section(QLatin1Char(':'), 1).trimmed();
        const rules::CardScriptLibrary::Lookup found = library.find(name);
        QStringList reasons;
        if (!found) {
            return QStringList{QStringLiteral("not loaded")};
        }
        const rules::FaceSupport support = rules::checkSupport(found.script->faces.first());
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            reasons.append(ability.reasons);
        }
        return reasons;
    };
    for (const char *path :
         {"m/mindslaver.txt", "w/worst_fears.txt", "s/sorin_markov.txt", "c/construct_a_cosmic_cube.txt"}) {
        EXPECT_EQ(reasonsOf(path), QStringList()) << path;
    }
    // `Combat$ True` controls one phase only, and Cruel Entertainment names the players by a choice: still manual.
    EXPECT_FALSE(reasonsOf("s/secret_of_bloodbending.txt").isEmpty());
    EXPECT_FALSE(reasonsOf("c/cruel_entertainment.txt").isEmpty());
}

TEST_F(ControlPlayerTest, ControllerRunsTheTargetsNextTurn)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    // Nothing changes before bob's turn begins.
    EXPECT_EQ(game->turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::HAND));

    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turnControllerOf(bobSeat), aliceSeat);
    ServerInfo_PlayerProperties props;
    players[1]->getProperties(props, false);
    EXPECT_EQ(props.turn_controller_id(), aliceSeat);
    EXPECT_TRUE(sees(players[0], players[1], ZoneNames::HAND));
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::SIDEBOARD)); // nothing from outside the game

    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    EXPECT_EQ(command(bob, draw()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(bob, nextTurn()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(bob, say()), Response::RespOk);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 1);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    EXPECT_EQ(command(alice, concede, bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, say(), bobSeat), Response::RespFunctionNotAllowed);

    // The control ends with the turn.
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), aliceSeat);
    EXPECT_EQ(game->turnControllerOf(bobSeat), -1);
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::HAND));
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, UndoTakesTheControlBack)
{
    startGame();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(command(alice, undo), Response::RespOk);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, NothingIsControlledOnceTheControllerConcedes)
{
    startGame();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    GameCommand concede;
    concede.MutableExtension(Command_Concede::ext);
    ASSERT_EQ(command(alice, concede), Response::RespOk);
    // The only opponent left, so the game is over: nothing is controlled between games.
    EXPECT_FALSE(game->getGameStarted());
    EXPECT_EQ(game->turnControllerOf(bobSeat), -1);
}

} // namespace
