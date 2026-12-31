/** @file t8_724a_control_notices_test.cpp
 *  @brief ControlPlayer (CR 722): the table is told when control of a turn starts and ends
 *         (Event_GameLogNotice TURN_CONTROL_STARTED / TURN_CONTROL_ENDED). Loads the real Forge scripts from
 *         FORGE_CARDSFOLDER (skipped without it).
 *  @ingroup Tests
 */

#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "keep_hands_test_helper.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "server.h"
#include "server_prerelease_event.h"
#include "server_protocolhandler.h"
#include "server_response_containers.h"
#include "server_room.h"

#include <QFile>
#include <QMetaObject>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_dump_zone.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_keep_hand_size.pb.h>
#include <libcockatrice/protocol/pb/command_leave_game.pb.h>
#include <libcockatrice/protocol/pb/command_match_draw.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_propose_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_stop_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/room_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_playerproperties.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/protocol/pb/session_commands.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/check_context.h>
#include <libcockatrice/rules/effect_registry.h>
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
    deck.addCard("Mindslaver", "main");
    deck.addCard("Sorin Markov", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Swamp", "side");
    return deck.writeToString_Native();
}

/// ControlPlayer stays manual until a client can play the controlled turn (`controlPlayer:no-client`,
/// gain_control.cpp). While this lives, the check runs without that one reason, so the scripts still reach the server
/// side.
class ControlPlayerSwitchedOn
{
public:
    ControlPlayerSwitchedOn()
    {
        const rules::EffectCheck *registered = rules::EffectRegistry::instance().find(QStringLiteral("ControlPlayer"));
        if (!registered) {
            ADD_FAILURE() << "ControlPlayer has no check";
            return;
        }
        original = *registered;
        rules::EffectCheck switchedOn = original;
        switchedOn.check = [check = original.check](const rules::CheckContext &context, rules::CheckResult &out) {
            check(context, out);
            out.settle(rules::RefusalReason::fromLegacy(QStringLiteral("controlPlayer:no-client")));
        };
        rules::EffectRegistry::instance().add(QStringLiteral("ControlPlayer"), switchedOn);
    }
    ~ControlPlayerSwitchedOn()
    {
        if (original.check) {
            rules::EffectRegistry::instance().add(QStringLiteral("ControlPlayer"), original);
        }
    }
    ControlPlayerSwitchedOn(const ControlPlayerSwitchedOn &) = delete;
    ControlPlayerSwitchedOn &operator=(const ControlPlayerSwitchedOn &) = delete;

private:
    rules::EffectCheck original;
};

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
    ControlPlayerSwitchedOn switchedOn;
    LowestRng testRng;
    Servatrice_InMemoryDatabaseInterface db;
    ScriptedServer server{&db};
    Server_Room *room = nullptr;
    Server_Game *game = nullptr;
    int nextCmdId = 1;
    TestHandler alice{&server, &db};
    TestHandler bob{&server, &db};
    TestHandler carol{&server, &db};
    Server_Player *players[3] = {};

    void SetUp() override
    {
        if (realScript("w/worst_fears.txt").isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER is not set";
        }
        setUpServer();
    }

    void setUpServer()
    {
        rng = &testRng;
        server.library.addScript("w/worst_fears.txt", realScript("w/worst_fears.txt"));
        server.library.addScript("m/mindslaver.txt", realScript("m/mindslaver.txt"));
        server.library.addScript("s/sorin_markov.txt", realScript("s/sorin_markov.txt"));
        server.library.addScript("f/forest.txt", "Name:Forest\nTypes:Basic Land Forest\n");
        addUser("alice", 1);
        addUser("bob", 2);
        addUser("carol", 3);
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
        auto *loginCmd = cont.add_session_command()->MutableExtension(Command_Login::ext);
        loginCmd->set_user_name(name);
        loginCmd->add_clientfeatures(COMMANDER_RULES_CLIENT_FEATURE);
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

    /// @p count players (2 or 3): players[0] is alice and takes the first turn, players[1] takes the next one.
    void startGame(int count = 2, bool commanderRules = false)
    {
        login(alice, "alice");
        login(bob, "bob");
        if (count > 2) {
            login(carol, "carol");
        }
        CommandContainer create;
        create.set_cmd_id(nextCmdId++);
        create.set_room_id(1);
        auto *cmd = create.add_room_command()->MutableExtension(Command_CreateGame::ext);
        cmd->set_description("g");
        cmd->set_max_players(count);
        cmd->set_automate_card_effects(true);
        cmd->set_commander_rules(commanderRules);
        ASSERT_EQ(send(alice, create), Response::RespOk);
        game = room->getGames().values().first();
        CommandContainer join;
        join.set_cmd_id(nextCmdId++);
        join.set_room_id(1);
        join.add_room_command()->MutableExtension(Command_JoinGame::ext)->set_game_id(game->getGameId());
        ASSERT_EQ(send(bob, join), Response::RespOk);
        if (count > 2) {
            ASSERT_EQ(send(carol, join), Response::RespOk);
        }
        std::vector<TestHandler *> handlers{&alice, &bob};
        if (count > 2) {
            handlers.push_back(&carol);
        }
        for (TestHandler *h : handlers) {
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
        keepAllOpeningHands(game);
        const int first = game->getActivePlayer();
        QList<int> ids;
        for (Server_AbstractParticipant *participant : game->getParticipants()) {
            ids.append(participant->getPlayerId());
        }
        std::sort(ids.begin(), ids.end());
        // Turns pass in seat order: the seat after the first one takes the next turn.
        const int firstIndex = static_cast<int>(ids.indexOf(first));
        for (int i = 0; i < count; ++i) {
            players[i] = qobject_cast<Server_Player *>(game->getParticipants().value(ids[(firstIndex + i) % count]));
        }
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
    static GameCommand keepHandSize()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_KeepHandSize::ext);
        return cmd;
    }
    static GameCommand offerDraw()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_OfferDraw::ext);
        return cmd;
    }
    static GameCommand acceptDraw()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_AcceptDraw::ext);
        return cmd;
    }
    static GameCommand rewindVote()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_RewindVote::ext);
        return cmd;
    }
    static GameCommand proposeShortcut()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ProposeShortcut::ext);
        return cmd;
    }
    static GameCommand stopShortcut()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_StopShortcut::ext);
        return cmd;
    }
    static GameCommand concedeCmd()
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_Concede::ext);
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

/// The notices of @p type carried by what @p h received since the last clear: (value, player id) pairs.
QList<QPair<int, int>> noticesOf(const TestHandler &h, Event_GameLogNotice::NoticeType type)
{
    QList<QPair<int, int>> found;
    for (const GameEventContainer &container : h.gameEvents) {
        for (const GameEvent &event : container.event_list()) {
            if (!event.HasExtension(Event_GameLogNotice::ext)) {
                continue;
            }
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            if (notice.notice_type() == type) {
                found.append({notice.value(), event.player_id()});
            }
        }
    }
    return found;
}
} // namespace

TEST_F(ControlPlayerTest, TableIsToldWhenControlStartsAndEnds)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    alice.gameEvents.clear();
    bob.gameEvents.clear();
    EXPECT_TRUE(noticesOf(alice, Event_GameLogNotice::TURN_CONTROL_STARTED).isEmpty());

    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turnControllerOf(bobSeat), aliceSeat);
    for (const TestHandler *h : {&alice, &bob}) {
        const auto started = noticesOf(*h, Event_GameLogNotice::TURN_CONTROL_STARTED);
        ASSERT_EQ(started.size(), 1);
        EXPECT_EQ(started[0].first, aliceSeat); // value: the controller
        EXPECT_EQ(started[0].second, bobSeat);  // sent for the controlled player
        EXPECT_TRUE(noticesOf(*h, Event_GameLogNotice::TURN_CONTROL_ENDED).isEmpty());
    }

    alice.gameEvents.clear();
    bob.gameEvents.clear();
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    for (const TestHandler *h : {&alice, &bob}) {
        const auto ended = noticesOf(*h, Event_GameLogNotice::TURN_CONTROL_ENDED);
        ASSERT_EQ(ended.size(), 1);
        EXPECT_EQ(ended[0].first, aliceSeat);
        EXPECT_EQ(ended[0].second, bobSeat);
        EXPECT_TRUE(noticesOf(*h, Event_GameLogNotice::TURN_CONTROL_STARTED).isEmpty());
    }
}

TEST_F(ControlPlayerTest, NoNoticesWithoutControl)
{
    startGame();
    alice.gameEvents.clear();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    EXPECT_TRUE(noticesOf(alice, Event_GameLogNotice::TURN_CONTROL_STARTED).isEmpty());
    EXPECT_TRUE(noticesOf(alice, Event_GameLogNotice::TURN_CONTROL_ENDED).isEmpty());
}
