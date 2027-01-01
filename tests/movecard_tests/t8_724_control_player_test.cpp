/** @file t8_724_control_player_test.cpp
 *  @brief ControlPlayer (CR 722): a player controls another player's next turn. The controller acts for that seat with
 *         CommandContainer.acting_player_id and sees what it sees; the controlled player makes no game decisions.
 *         Loads the real Forge scripts from FORGE_CARDSFOLDER (skipped without it).
 *  @ingroup Tests
 */

#include "game/effect_support_move_verdict.h"
#include "game/server_abstract_participant.h"
#include "game/server_abstract_player.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "keep_hands_test_helper.h"
#include "libcockatrice/protocol/pb/response.pb.h"
#include "libcockatrice/protocol/pb/server_message.pb.h"
#include "libcockatrice/server/dev/servatrice_in_memory_database_interface.h"
#include "movecard_test_fixture.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_propose_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_ready_start.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_stop_shortcut.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/commands.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

QString realScript(const QString &relative)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + QLatin1Char('/') + relative);
    return !folder.isEmpty() && file.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(file.readAll())
                                                                                 : QString();
}

bool gSearchDeck = false; ///< the search-control tests deal Test Seek and the Agent instead of the control cards

QString deckText()
{
    DeckList deck;
    if (gSearchDeck) {
        deck.addCard("Test Seek", "main");
        deck.addCard("Test Self Seek", "main");
        deck.addCard("Test Agent", "main");
        for (int i = 0; i < 40; ++i) {
            deck.addCard("Forest", "main");
        }
        return deck.writeToString_Native();
    }
    deck.addCard("Worst Fears", "main");
    deck.addCard("Secret of Bloodbending", "main");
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

using movecard_test::LowestRng;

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
        server.library.addScript("s/secret_of_bloodbending.txt", realScript("s/secret_of_bloodbending.txt"));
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
        const int first = game->turn().getActivePlayer();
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
        castSpellAtBob("Worst Fears", -1);
    }

    /// Alice casts @p name at bob and resolves it; @p optionalPaid (0/1) is her answer to an additional cost.
    void castSpellAtBob(const char *name, int optionalPaid)
    {
        Server_Card *spell = nullptr;
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size() && !spell; ++i) {
                if (cards[i]->getName() == name) {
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
        if (optionalPaid >= 0) {
            // "Was the additional cost paid?": option 0 is paid, 1 is not.
            const PendingResolve *prompt = game->getPendingResolve();
            ASSERT_NE(prompt, nullptr);
            Command_PromptResponse answer;
            answer.set_prompt_id(prompt->promptId);
            answer.add_option(optionalPaid > 0 ? 0 : 1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, ges), Response::RespOk);
        }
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
    const QStringList noClient{QStringLiteral("controlPlayer:no-client")};
    for (const char *path :
         {"m/mindslaver.txt", "w/worst_fears.txt", "s/sorin_markov.txt", "c/construct_a_cosmic_cube.txt"}) {
        // Manual only because no client can play the controlled turn yet; the server reads all of the script.
        QStringList reasons = reasonsOf(path);
        reasons.removeDuplicates();
        EXPECT_EQ(reasons, noClient) << path;
        const ControlPlayerSwitchedOn switchedOn;
        EXPECT_EQ(reasonsOf(path), QStringList()) << path;
    }
    // Secret of Bloodbending: `Combat$ True` is read now; only the missing client keeps it manual.
    QStringList bloodbending = reasonsOf("s/secret_of_bloodbending.txt");
    bloodbending.removeDuplicates();
    EXPECT_EQ(bloodbending, noClient);
    // Cruel Entertainment names the players by a choice: still manual.
    const ControlPlayerSwitchedOn switchedOn;
    EXPECT_EQ(reasonsOf("s/secret_of_bloodbending.txt"), QStringList());
    EXPECT_FALSE(reasonsOf("c/cruel_entertainment.txt").isEmpty());
}

TEST_F(ControlPlayerTest, ControllerRunsTheTargetsNextTurn)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    // Nothing changes before bob's turn begins.
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::HAND));

    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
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
    ASSERT_EQ(game->turn().getActivePlayer(), aliceSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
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
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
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
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
}

TEST_F(ControlPlayerTest, ControllerCannotMakeOutOfGameChoicesForTheControlledPlayer)
{
    startGame();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), players[0]->getPlayerId());
    // A match game, where a draw can be offered and accepted (cockatrice-commander#721).
    game->setMatchResultStrategy(new Server_PrereleaseMatchResult({}, "alice", "bob"));
    ASSERT_EQ(command(alice, offerDraw()), Response::RespOk); // alice's own offer
    // CR 722.4: the controller makes no choice outside the game for the player: no draw, no rewind vote, no shortcut.
    EXPECT_EQ(command(alice, offerDraw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, acceptDraw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, rewindVote(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, proposeShortcut(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, stopShortcut(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(static_cast<Server_PrereleaseMatchResult *>(game->getMatchResultStrategy())->isDecided());
    // Not the game actions of their turn, nor a draw offer or a shortcut.
    EXPECT_EQ(command(bob, offerDraw()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(bob, proposeShortcut()), Response::RespFunctionNotAllowed);
    // The controller still plays the turn.
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespOk);
    // The controlled player keeps those that are theirs to give: a rewind vote and a draw acceptance. The game
    // action above withdrew alice's offer, so offer again.
    EXPECT_NE(command(bob, rewindVote()), Response::RespFunctionNotAllowed);
    ASSERT_EQ(command(alice, offerDraw()), Response::RespOk);
    EXPECT_EQ(command(bob, acceptDraw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, ControllerSeesWhatTheControlledPlayerMayLookAt)
{
    startGame();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    // A face-down exiled card of bob's that only bob may look at (DIG-WITHMAYLOOK).
    Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
    ASSERT_FALSE(deck->getCards().isEmpty());
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, deck, {&move}, zone(players[1], ZoneNames::EXILE), 0, 0), Response::RespOk);
    Server_Card *exiled = zone(players[1], ZoneNames::EXILE)->getCards().first();
    exiled->setFaceDown(true);
    exiled->addMayLookFaceDown(bobSeat);
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::EXILE)); // not yet: alice does not control bob's turn
    EXPECT_TRUE(sees(players[1], players[1], ZoneNames::EXILE));
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), players[0]->getPlayerId());
    EXPECT_TRUE(sees(players[0], players[1], ZoneNames::EXILE)); // CR 722.2: all bob could see
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    EXPECT_FALSE(sees(players[0], players[1], ZoneNames::EXILE));
}

TEST_F(ControlPlayerTest, ConcedingEndsTheControlInAThreePlayerGame)
{
    startGame(3);
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);

    // The controller concedes mid-turn: the others are told at once, and conceding back does not bring it back.
    bob.gameEvents.clear();
    ASSERT_EQ(command(alice, concedeCmd()), Response::RespOk);
    ASSERT_TRUE(game->getGameStarted());
    ServerInfo_PlayerProperties props;
    players[1]->getProperties(props, false);
    EXPECT_FALSE(props.has_turn_controller_id());
    EXPECT_FALSE(bob.gameEvents.empty());
    GameCommand unconcede;
    unconcede.MutableExtension(Command_Unconcede::ext);
    ASSERT_EQ(command(alice, unconcede), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, ConcedingBeforeTheTurnCancelsThePendingControl)
{
    startGame(3);
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    GameCommand unconcede;
    unconcede.MutableExtension(Command_Unconcede::ext);
    ASSERT_EQ(command(alice, concedeCmd()), Response::RespOk);
    ASSERT_EQ(command(alice, unconcede), Response::RespOk);
    // The effect's controller left: bob takes the turn himself, even after alice came back.
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, MindslaverActivatedThroughItsScriptControlsTheNextTurn)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    // Mindslaver and four Forests in play, as alice.
    const auto putOnTable = [&](const char *name) -> Server_Card * {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    return zone(players[0], ZoneNames::TABLE)->getCards().last();
                }
            }
        }
        return nullptr;
    };
    Server_Card *slaver = putOnTable("Mindslaver");
    ASSERT_NE(slaver, nullptr);
    const int slaverId = slaver->getId();
    QList<int> forests;
    for (int i = 0; i < 4; ++i) {
        Server_Card *forest = putOnTable("Forest");
        ASSERT_NE(forest, nullptr);
        forests.append(forest->getId());
    }
    GameCommand activate;
    auto *act = activate.MutableExtension(Command_ActivateAbility::ext);
    act->set_card_id(slaverId);
    act->set_ability_index(0);
    act->set_pay_cost(true);
    ASSERT_EQ(command(alice, activate), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    const int abilityId = zone(players[0], ZoneNames::STACK)->getCards().first()->getId();
    // The target, then the cost: {4} from the Forests, {T} and the sacrifice from Mindslaver itself.
    GameCommand arrow;
    auto *arrowCmd = arrow.MutableExtension(Command_CreateArrow::ext);
    arrowCmd->set_start_player_id(aliceSeat);
    arrowCmd->set_start_zone(ZoneNames::STACK);
    arrowCmd->set_start_card_id(abilityId);
    arrowCmd->set_target_player_id(bobSeat);
    ASSERT_EQ(command(alice, arrow), Response::RespOk);
    GameCommand payCmd;
    auto *pay = payCmd.MutableExtension(Command_PayCost::ext);
    pay->set_card_id(abilityId);
    pay->mutable_payment()->set_g(4);
    for (int id : forests) {
        pay->add_sources()->set_card_id(id);
    }
    ASSERT_EQ(command(alice, payCmd), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(slaverId), nullptr) << "sacrificed as the cost";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(abilityId);
    ASSERT_EQ(command(alice, resolve), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1); // not before bob's turn begins
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    EXPECT_EQ(command(bob, draw()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespOk);
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
}

TEST_F(ControlPlayerTest, ControllerSeesWhatTheControlledPlayerMayLookAtInAnotherZone)
{
    startGame(3);
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    // A face-down exiled card in carol's zone that only bob may look at: CR 722.2 gives alice what bob could see, and
    // bob (not carol, the zone's owner) is the player whose permission counts.
    Server_CardZone *deck = zone(players[2], ZoneNames::DECK);
    ASSERT_FALSE(deck->getCards().isEmpty());
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->moveCard(ges, deck, {&move}, zone(players[2], ZoneNames::EXILE), 0, 0), Response::RespOk);
    Server_Card *exiled = zone(players[2], ZoneNames::EXILE)->getCards().first();
    exiled->setFaceDown(true);
    exiled->addMayLookFaceDown(bobSeat);
    EXPECT_FALSE(sees(players[0], players[2], ZoneNames::EXILE));
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), players[0]->getPlayerId());
    EXPECT_TRUE(sees(players[0], players[2], ZoneNames::EXILE));
    EXPECT_FALSE(sees(players[1], players[2], ZoneNames::HAND)); // bob's own view of a hand is unchanged
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    EXPECT_FALSE(sees(players[0], players[2], ZoneNames::EXILE));
}

TEST_F(ControlPlayerTest, ControllerDoesNotSeeWhatOnlyAnotherPlayerMayLookAt)
{
    startGame(3);
    const int carolSeat = players[2]->getPlayerId();
    castWorstFears();
    Server_CardZone *deck = zone(players[2], ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(0);
    GameEventStorage ges;
    ASSERT_EQ(players[2]->moveCard(ges, deck, {&move}, zone(players[2], ZoneNames::EXILE), 0, 0), Response::RespOk);
    Server_Card *exiled = zone(players[2], ZoneNames::EXILE)->getCards().first();
    exiled->setFaceDown(true);
    exiled->addMayLookFaceDown(carolSeat);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().turnControllerOf(players[1]->getPlayerId()), players[0]->getPlayerId());
    EXPECT_FALSE(sees(players[0], players[2], ZoneNames::EXILE)); // carol's permission is not bob's
}

TEST_F(ControlPlayerTest, ControllerCannotReachTheControlledPlayersSideboard)
{
    startGame();
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), players[0]->getPlayerId());
    const int sideboardBefore = zone(players[1], ZoneNames::SIDEBOARD)->getCards().size();
    ASSERT_GT(sideboardBefore, 0);

    // CR 722.4a: nothing from outside the game, so no look at, reveal of or move from the sideboard.
    GameCommand dump;
    auto *dumpCmd = dump.MutableExtension(Command_DumpZone::ext);
    dumpCmd->set_player_id(bobSeat);
    dumpCmd->set_zone_name(ZoneNames::SIDEBOARD);
    dumpCmd->set_number_cards(-1);
    EXPECT_EQ(command(alice, dump, bobSeat), Response::RespFunctionNotAllowed);
    dumpCmd->set_zone_name(ZoneNames::DECK); // a look at the library is not a game action either
    EXPECT_EQ(command(alice, dump, bobSeat), Response::RespFunctionNotAllowed);

    GameCommand reveal;
    auto *revealCmd = reveal.MutableExtension(Command_RevealCards::ext);
    revealCmd->set_zone_name(ZoneNames::SIDEBOARD);
    revealCmd->add_card_id(0);
    revealCmd->set_player_id(players[0]->getPlayerId());
    EXPECT_EQ(command(alice, reveal, bobSeat), Response::RespFunctionNotAllowed);

    GameCommand revealRandom;
    auto *randomCmd = revealRandom.MutableExtension(Command_RevealRandomCards::ext);
    randomCmd->set_zone_name(ZoneNames::SIDEBOARD);
    randomCmd->set_number_of_cards(1);
    randomCmd->set_player_id(players[0]->getPlayerId());
    EXPECT_EQ(command(alice, revealRandom, bobSeat), Response::RespFunctionNotAllowed);

    const auto moveFrom = [&](const char *startZone, const char *targetZone, int cardId) {
        GameCommand move;
        auto *moveCmd = move.MutableExtension(Command_MoveCard::ext);
        moveCmd->set_start_player_id(bobSeat);
        moveCmd->set_start_zone(startZone);
        moveCmd->mutable_cards_to_move()->add_card()->set_card_id(cardId);
        moveCmd->set_target_player_id(bobSeat);
        moveCmd->set_target_zone(targetZone);
        moveCmd->set_x(0);
        moveCmd->set_y(0);
        return command(alice, move, bobSeat);
    };
    const int sideboardCard = zone(players[1], ZoneNames::SIDEBOARD)->getCards().first()->getId();
    EXPECT_EQ(moveFrom(ZoneNames::SIDEBOARD, ZoneNames::HAND, sideboardCard), Response::RespFunctionNotAllowed);
    const int handCard = zone(players[1], ZoneNames::HAND)->getCards().first()->getId();
    EXPECT_EQ(moveFrom(ZoneNames::HAND, ZoneNames::SIDEBOARD, handCard), Response::RespFunctionNotAllowed);
    EXPECT_EQ(zone(players[1], ZoneNames::SIDEBOARD)->getCards().size(), sideboardBefore);

    // What is in the game stays the controller's to move.
    EXPECT_EQ(moveFrom(ZoneNames::HAND, ZoneNames::TABLE, handCard), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ControlPlayerTest, ControllerLeavingResyncsTheOthers)
{
    startGame(3);
    const int bobSeat = players[1]->getPlayerId();
    castWorstFears();
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    ASSERT_EQ(game->turn().turnControllerOf(bobSeat), players[0]->getPlayerId());
    const auto stateEvents = [](const TestHandler &h) {
        int count = 0;
        for (const GameEventContainer &container : h.gameEvents) {
            for (int i = 0; i < container.event_list_size(); ++i) {
                count += container.event_list(i).HasExtension(Event_GameStateChanged::ext) ? 1 : 0;
            }
        }
        return count;
    };
    bob.gameEvents.clear();
    carol.gameEvents.clear();
    GameCommand leave;
    leave.MutableExtension(Command_LeaveGame::ext);
    ASSERT_EQ(command(alice, leave), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    // The control ended with the controller: bob and carol each get their state again.
    EXPECT_GE(stateEvents(bob), 1);
    EXPECT_GE(stateEvents(carol), 1);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, SorinMarkovUltimateControlsTheNextTurn)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    Server_Card *sorin = nullptr;
    for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
        const QList<Server_Card *> cards = zone(players[0], from)->getCards();
        for (int i = 0; i < cards.size() && !sorin; ++i) {
            if (cards[i]->getName() == "Sorin Markov") {
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move}, zone(players[0], ZoneNames::TABLE),
                                               0, 0),
                          Response::RespOk);
                sorin = zone(players[0], ZoneNames::TABLE)->getCards().last();
            }
        }
    }
    ASSERT_NE(sorin, nullptr);
    ASSERT_TRUE(sorin->setCounterByType(QStringLiteral("loyalty"), 7));
    const int sorinId = sorin->getId();
    GameCommand activate;
    auto *act = activate.MutableExtension(Command_ActivateAbility::ext);
    act->set_card_id(sorinId);
    act->set_ability_index(2); // the -7
    act->set_pay_cost(true);
    ASSERT_EQ(command(alice, activate), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    const int abilityId = zone(players[0], ZoneNames::STACK)->getCards().first()->getId();
    GameCommand arrow;
    auto *arrowCmd = arrow.MutableExtension(Command_CreateArrow::ext);
    arrowCmd->set_start_player_id(aliceSeat);
    arrowCmd->set_start_zone(ZoneNames::STACK);
    arrowCmd->set_start_card_id(abilityId);
    arrowCmd->set_target_player_id(bobSeat);
    ASSERT_EQ(command(alice, arrow), Response::RespOk);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(abilityId);
    ASSERT_EQ(command(alice, resolve), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1); // not before bob's turn begins
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    EXPECT_EQ(command(bob, draw()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespOk);
}

/// A controlled turn whose cleanup waits because the hand is over its limit (Commander). It takes the control from the
/// server directly, so it needs no Forge scripts.
class ControlledTurnHandSizeTest : public ControlPlayerTest
{
protected:
    void SetUp() override
    {
        setUpServer();
    }

    /// Bob's turn, controlled by alice, held at its cleanup with nine cards in bob's hand.
    void holdTheControlledTurn()
    {
        startGame(2, true);
        const int aliceSeat = players[0]->getPlayerId();
        const int bobSeat = players[1]->getPlayerId();
        game->turn().setPendingTurnControl(bobSeat, aliceSeat);
        ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
        ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
        ASSERT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
        GameEventStorage ges;
        players[1]->drawCards(ges, 9 - handSize());
        ASSERT_EQ(handSize(), 9);
        ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
        ASSERT_EQ(game->turn().getActivePlayer(), bobSeat) << "the hand is over its limit";
        ASSERT_EQ(game->handSizeHeldPlayer(), bobSeat);
        ASSERT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    }

    int handSize() const
    {
        return zone(players[1], ZoneNames::HAND)->getCards().size();
    }

    void expectTheTurnWentOn()
    {
        EXPECT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
        EXPECT_EQ(game->handSizeHeldPlayer(), -1);
        EXPECT_EQ(game->turn().turnControllerOf(players[1]->getPlayerId()), -1);
    }
};

TEST_F(ControlledTurnHandSizeTest, ControllerKeepsTheHandAndTheTurnGoesOn)
{
    ASSERT_NO_FATAL_FAILURE(holdTheControlledTurn());
    const int bobSeat = players[1]->getPlayerId();
    // Not bob's to decide, and alice's own seat holds nothing: only the controller, for bob's seat.
    EXPECT_EQ(command(bob, keepHandSize()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, keepHandSize()), Response::RespContextError);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(command(alice, keepHandSize(), bobSeat), Response::RespOk);
    EXPECT_EQ(handSize(), 9);
    expectTheTurnWentOn();
}

TEST_F(ControlledTurnHandSizeTest, ControllerDiscardsToTheLimitAndTheTurnGoesOn)
{
    ASSERT_NO_FATAL_FAILURE(holdTheControlledTurn());
    const int bobSeat = players[1]->getPlayerId();
    for (int left = 8; left >= 7; --left) {
        ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
        GameCommand discard;
        auto *move = discard.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(bobSeat);
        move->set_start_zone(ZoneNames::HAND);
        move->mutable_cards_to_move()->add_card()->set_card_id(
            zone(players[1], ZoneNames::HAND)->getCards().first()->getId());
        move->set_target_player_id(bobSeat);
        move->set_target_zone(ZoneNames::GRAVE);
        move->set_x(0);
        move->set_y(0);
        ASSERT_EQ(command(alice, discard, bobSeat), Response::RespOk);
        EXPECT_EQ(handSize(), left);
    }
    expectTheTurnWentOn();
}

TEST(ControlPlayerSupport, CombatOnlyScopeIsRead)
{
    const auto reasonsOfText = [](const char *params) {
        const rules::FaceSupport support = rules::checkSupport(
            rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                                    "A:SP$ ControlPlayer | ValidTgts$ Opponent | ") +
                                     QString::fromLatin1(params) + QLatin1Char('\n'))
                .faces[0]);
        QStringList out;
        for (const rules::AbilitySupport &ability : support.abilities) {
            out.append(ability.reasons);
        }
        out.removeDuplicates();
        return out;
    };
    // Only the missing client keeps `Combat$ True` manual; the scope itself is read.
    EXPECT_EQ(reasonsOfText("Combat$ True"), QStringList{QStringLiteral("controlPlayer:no-client")});
    EXPECT_TRUE(reasonsOfText("Combat$ False").contains(QStringLiteral("param:Combat")));
}

TEST_F(ControlPlayerTest, CombatOnlyControlStartsAtBeginCombatAndEndsWithTheCombatPhase)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, true);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    // The turn itself is bob's own.
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    EXPECT_EQ(command(bob, draw()), Response::RespOk);

    game->turn().setActivePhase(4);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    ServerInfo_PlayerProperties props;
    players[1]->getProperties(props, false);
    EXPECT_EQ(props.turn_controller_id(), aliceSeat);
    EXPECT_TRUE(props.turn_control_combat_only());
    EXPECT_EQ(command(bob, draw()), Response::RespFunctionNotAllowed);
    EXPECT_EQ(command(alice, draw(), bobSeat), Response::RespOk);

    game->turn().setActivePhase(6);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    game->turn().setActivePhase(9);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    ServerInfo_PlayerProperties after;
    players[1]->getProperties(after, false);
    EXPECT_FALSE(after.has_turn_controller_id());
    EXPECT_FALSE(after.turn_control_combat_only());
    EXPECT_EQ(command(bob, draw()), Response::RespOk);
}

TEST_F(ControlPlayerTest, CombatOnlyControlWaitsForTheTargetsOwnCombat)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, true);
    // Alice's combat is not bob's.
    game->turn().setActivePhase(4);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), bobSeat);
    EXPECT_EQ(game->turn().pendingTurnController(bobSeat), aliceSeat);
    EXPECT_TRUE(game->turn().pendingTurnControlCombatOnly(bobSeat));
    game->turn().setActivePhase(4);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    // A turn passed on inside the combat phase ends the control with it.
    ASSERT_EQ(command(alice, nextTurn(), bobSeat), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
}

TEST_F(ControlPlayerTest, CombatOnlyControlStartsWhenBeginCombatIsSkipped)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, true);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    game->turn().setActivePhase(5); // straight into the declare attackers step
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    game->turn().setActivePhase(9);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
}

TEST_F(ControlPlayerTest, CombatOnlyControlEndsBeforeAnExtraCombatPhase)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, true);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    game->turn().setActivePhase(4);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    // An extra combat phase straight after the end of combat is not covered by that control.
    game->turn().setActivePhase(8);
    game->turn().setActivePhase(4);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), -1);
}

TEST_F(ControlPlayerTest, CombatOnlyControlDoesNotReplaceAWholeTurnControl)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, false);
    game->turn().setPendingTurnControl(bobSeat, aliceSeat, true);
    EXPECT_FALSE(game->turn().pendingTurnControlCombatOnly(bobSeat));
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    EXPECT_EQ(game->turn().turnControllerOf(bobSeat), aliceSeat);
    EXPECT_FALSE(game->turn().turnControlIsCombatOnly(bobSeat));
}

TEST_F(ControlPlayerTest, SecretOfBloodbendingPaidControlsTheWholeTurn)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    const ControlPlayerSwitchedOn switchedOn;
    castSpellAtBob("Secret of Bloodbending", 1);
    EXPECT_EQ(game->turn().pendingTurnController(bobSeat), aliceSeat);
    EXPECT_FALSE(game->turn().pendingTurnControlCombatOnly(bobSeat));
}

TEST_F(ControlPlayerTest, SecretOfBloodbendingUnpaidControlsOnlyTheCombat)
{
    startGame();
    const int aliceSeat = players[0]->getPlayerId();
    const int bobSeat = players[1]->getPlayerId();
    const ControlPlayerSwitchedOn switchedOn;
    castSpellAtBob("Secret of Bloodbending", 0);
    EXPECT_EQ(game->turn().pendingTurnController(bobSeat), aliceSeat);
    EXPECT_TRUE(game->turn().pendingTurnControlCombatOnly(bobSeat));
}

/// SEARCH-CONTROL (CR 722.2, 701.19): Opposition Agent's static makes its controller answer an opponent's searches.
class SearchControlTest : public ControlPlayerTest
{
protected:
    void SetUp() override
    {
        gSearchDeck = true;
        rng = &testRng;
        server.library.addScript("t/test_seek.txt",
                                 "Name:Test Seek\nManaCost:1\nTypes:Sorcery\n"
                                 "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land | "
                                 "ChangeNum$ 1 | DefinedPlayer$ Player.Opponent | Shuffle$ True\n");
        server.library.addScript("t/test_self_seek.txt",
                                 "Name:Test Self Seek\nManaCost:1\nTypes:Sorcery\n"
                                 "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land | "
                                 "ChangeNum$ 1 | Shuffle$ True\n");
        server.library.addScript("t/test_agent.txt", agentScript());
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
        gSearchDeck = false;
        ControlPlayerTest::TearDown();
    }

    static QString agentScript()
    {
        return QStringLiteral("Name:Test Agent\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
                              "S:Mode$ Continuous | Affected$ Opponent | ControlOpponentsSearchingLibrary$ You\n");
    }

    Server_Card *moveTo(Server_Player *player, const char *name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    return zone(player, to)->getCards().last();
                }
            }
        }
        ADD_FAILURE() << "no " << name;
        return nullptr;
    }

    /// Alice casts Test Seek (bob searches his own library); returns who the open prompt is for, -1 for none.
    int castSeek()
    {
        Server_Card *spell = moveTo(players[0], "Test Seek", ZoneNames::STACK);
        if (!spell) {
            return -1;
        }
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        EXPECT_EQ(command(alice, resolve), Response::RespOk);
        const PendingResolve *prompt = game->getPendingResolve();
        return prompt ? prompt->responderId : -1;
    }

    Response::ResponseCode answerAs(Server_Player *who, int option)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        if (!prompt) {
            return Response::RespContextError;
        }
        Command_PromptResponse answer;
        answer.set_prompt_id(prompt->promptId);
        answer.add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return who->cmdPromptResponse(answer, rc, ges);
    }
};

TEST(SearchControlSupport, StaticIsReadAndOnlyTheReplacementRemains)
{
    const auto reasonsOf = [](const QString &params) {
        const rules::FaceSupport support = rules::checkSupport(
            rules::CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:1/1\nS:") +
                                     params + QLatin1Char('\n'))
                .faces[0]);
        return support.vetoReasons.join(QLatin1Char(','));
    };
    EXPECT_EQ(reasonsOf("Mode$ Continuous | Affected$ Opponent | ControlOpponentsSearchingLibrary$ You"), QString());
    EXPECT_EQ(reasonsOf("Mode$ Continuous | Affected$ Player.Opponent | ControlOpponentsSearchingLibrary$ You"),
              QString());
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Player | ControlOpponentsSearchingLibrary$ You")
                    .contains(QStringLiteral("ControlOpponentsSearchingLibrary")));
    EXPECT_TRUE(reasonsOf("Mode$ Continuous | Affected$ Opponent | ControlOpponentsSearchingLibrary$ Opponent")
                    .contains(QStringLiteral("ControlOpponentsSearchingLibrary")));
}

TEST_F(SearchControlTest, WithoutTheStaticTheSearcherAnswersHisOwnPrompt)
{
    startGame();
    EXPECT_EQ(castSeek(), players[1]->getPlayerId());
}

TEST_F(SearchControlTest, TheStaticMakesItsControllerAnswerTheOpponentsSearch)
{
    startGame();
    ASSERT_NE(moveTo(players[0], "Test Agent", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(game->searchControllerOf(players[1]), players[0]);
    EXPECT_EQ(game->searchControllerOf(players[0]), nullptr) << "only opponents are controlled";
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int libBefore = zone(players[1], ZoneNames::DECK)->getCards().size();
    ASSERT_EQ(castSeek(), players[0]->getPlayerId()) << "the Agent's controller is asked, not the searcher";
    EXPECT_NE(answerAs(players[1], 0), Response::RespOk) << "the searcher makes no choice";
    ASSERT_EQ(answerAs(players[0], 0), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore + 1)
        << "the found card goes where the search says: the searcher's hand";
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), libBefore - 1);
}

TEST_F(SearchControlTest, TheControllerOfTheAgentsControllerSeesAndAnswersTheControlledSearch)
{
    // CR 722.2: Carol controls Ann's turn (Mindslaver), Ann controls the Agent and answers Alice's search. Carol
    // makes Ann's choices, so she must see the full search question and the searcher's view, and may answer for Ann.
    startGame(3);
    const int aliceSeat = players[0]->getPlayerId(); // searcher
    const int annSeat = players[1]->getPlayerId();   // Agent's controller
    const int carolSeat = players[2]->getPlayerId(); // controls Ann's turn
    ASSERT_NE(moveTo(players[1], "Test Agent", ZoneNames::TABLE), nullptr);
    ASSERT_NE(moveTo(players[0], "Forest", ZoneNames::HAND), nullptr);
    game->turn().setPendingTurnControl(annSeat, carolSeat);
    ASSERT_EQ(command(alice, nextTurn()), Response::RespOk);
    ASSERT_EQ(game->turn().getActivePlayer(), annSeat);
    ASSERT_EQ(game->turn().turnControllerOf(annSeat), carolSeat);

    Server_Card *spell = moveTo(players[0], "Test Self Seek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    alice.gameEvents.clear();
    bob.gameEvents.clear();
    carol.gameEvents.clear();
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(command(alice, resolve), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->responderId, annSeat);

    EXPECT_TRUE(game->controlsSearchOf(players[1], aliceSeat));
    EXPECT_EQ(game->searchControlledBy(players[1]), aliceSeat);
    EXPECT_TRUE(game->controlsSearchOf(players[2], aliceSeat)) << "the controller of the search responder acts for it";
    EXPECT_EQ(game->searchControlledBy(players[2]), aliceSeat);
    EXPECT_FALSE(game->controlsSearchOf(players[0], aliceSeat));
    EXPECT_TRUE(sees(players[2], players[0], ZoneNames::HAND))
        << "Carol sees the searcher's hand through the search Ann controls";

    const auto lastPromptOptions = [](const TestHandler &h) {
        int options = -1;
        for (const GameEventContainer &container : h.gameEvents) {
            for (const GameEvent &event : container.event_list()) {
                if (event.HasExtension(Event_PromptRequest::ext)) {
                    options = event.GetExtension(Event_PromptRequest::ext).prompt().options_size();
                }
            }
        }
        return options;
    };
    const auto statePendingOptions = [](const TestHandler &h) {
        int options = -1;
        for (const GameEventContainer &container : h.gameEvents) {
            for (const GameEvent &event : container.event_list()) {
                if (event.HasExtension(Event_GameStateChanged::ext)) {
                    options = event.GetExtension(Event_GameStateChanged::ext).pending_prompt().options_size();
                }
            }
        }
        return options;
    };
    EXPECT_GT(lastPromptOptions(alice), 0) << "the searcher sees their own choices";
    EXPECT_GT(lastPromptOptions(bob), 0) << "the responder Ann gets the full question";
    EXPECT_GT(lastPromptOptions(carol), 0) << "Carol gets the full question, not the stripped one";
    EXPECT_GT(statePendingOptions(carol), 0) << "the reconnect state shows Carol the full question";

    GameCommand response;
    auto *answer = response.MutableExtension(Command_PromptResponse::ext);
    answer->set_prompt_id(prompt->promptId);
    answer->add_option(0);
    ASSERT_EQ(command(carol, response, annSeat), Response::RespOk) << "Carol answers the controlled search for Ann";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(sees(players[2], players[0], ZoneNames::HAND)) << "the CR 722.2 view ends with the search";
}

TEST_F(SearchControlTest, TheControllersOwnSearchIsNotControlled)
{
    startGame();
    ASSERT_NE(moveTo(players[0], "Test Agent", ZoneNames::TABLE), nullptr);
    Server_Card *spell = moveTo(players[1], "Test Seek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    // Bob's Seek makes alice (his opponent) search: she answers it, the Agent does not control its own controller.
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(command(bob, resolve), Response::RespOk);
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->responderId, players[0]->getPlayerId());
}

/// t8-984: the Agent's `FoundSearchingLibrary$` line (body without the Effect follow-up, which stays refused until
/// t8-985) exiles the card an opponent's own-library search found, and only that.
static const char *kFoundLines =
    "Name:Test Agent\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
    "S:Mode$ Continuous | Affected$ Opponent | ControlOpponentsSearchingLibrary$ You\n"
    "R:Event$ Moved | ValidCard$ Card.OppOwn | FoundSearchingLibrary$ True | Origin$ Library | ReplaceWith$ RepExile | "
    "ActiveZones$ Battlefield\n"
    "SVar:RepExile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n";

TEST_F(SearchControlTest, ACardAnOpponentFindsIsExiledInsteadOfGoingToHisHand)
{
    server.library.addScript("t/test_agent.txt", QString::fromLatin1(kFoundLines));
    startGame();
    ASSERT_NE(moveTo(players[0], "Test Agent", ZoneNames::TABLE), nullptr);
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int libBefore = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int exileBefore = zone(players[1], ZoneNames::EXILE)->getCards().size();
    ASSERT_EQ(castSeek(), players[0]->getPlayerId());
    ASSERT_EQ(answerAs(players[0], 0), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore) << "not into the hand";
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), exileBefore + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), libBefore - 1);
}

TEST_F(SearchControlTest, TheControllersOwnFoundCardAndNonSearchMovesAreNotExiled)
{
    server.library.addScript("t/test_agent.txt", QString::fromLatin1(kFoundLines));
    startGame();
    ASSERT_NE(moveTo(players[0], "Test Agent", ZoneNames::TABLE), nullptr);
    // Not a search: a draw / mill / scry move out of bob's library is never matched by the line.
    const Server_Card *top = zone(players[1], ZoneNames::DECK)->getCards().first();
    const effectsupport::MoveVerdict plain =
        effectsupport::moveVerdict(server.library, serverrules::livePlayers(game), top, players[1], players[1],
                                   QStringLiteral("Library"), QStringLiteral("Hand"));
    EXPECT_EQ(plain.blocker, nullptr);
    EXPECT_EQ(plain.redirector, nullptr);
    const effectsupport::MoveVerdict found = effectsupport::moveVerdict(
        server.library, serverrules::livePlayers(game), top, players[1], players[1], QStringLiteral("Library"),
        QStringLiteral("Hand"), effectsupport::DiscardCause::Unknown, false, {}, -1, true);
    EXPECT_NE(found.redirector, nullptr) << "the same move found by a search is redirected";
    EXPECT_EQ(found.zone, QString::fromLatin1(ZoneNames::EXILE));
    // The Agent's controller searching their own library: their found card is theirs, so it is untouched.
    const int aliceHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *spell = moveTo(players[1], "Test Seek", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(command(bob, resolve), Response::RespOk);
    ASSERT_EQ(answerAs(players[0], 0), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), aliceHand + 1);
}

} // namespace
