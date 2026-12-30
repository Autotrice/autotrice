/** @file this_turn_entered_test.cpp
 *  @brief THIS-TURN-ENTERED: the per-card record of the turn a card entered its zone and where from
 *         (`ThisTurnEntered`, `ThisTurnEnteredFrom_<Zone>` selectors): moves, tokens, the turn boundary, undo,
 * reconnect.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_self_state.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Giant", "Test Giant", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnteredTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("giant", kGiant);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    /// Moves the first card called @p name from zone @p from to zone @p to and returns it (by position in a library).
    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        Server_CardZone *source = zone(player, from);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove cardToMove;
                cardToMove.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&cardToMove}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    bool matches(const char *selector, Server_Card *card) const
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(QString::fromLatin1(selector));
        EXPECT_TRUE(parsed.isSupported()) << selector;
        return parsed.matches(serverrules::factsOf(server.library, card, true)) == rules::Match::Yes;
    }

    /// Evaluates a Forge count from @p player's side against the turn history now.
    std::optional<int> evalCount(Server_Player *player, const char *expr) const
    {
        const rules::CountExpr parsed = rules::CountExpr::parse(QString::fromLatin1(expr), {});
        EXPECT_TRUE(parsed.isSupported()) << expr << " " << parsed.unsupported.join(",").toStdString();
        rules::BoardView board;
        board.turnHistory = game->getTurnHistory();
        board.viewerId = player->getPlayerId();
        for (Server_Player *p : players) {
            if (p != player) {
                board.opponentIds.append(p->getPlayerId());
            }
        }
        return parsed.evaluate(board);
    }
};

TEST_F(EnteredTest, AMovedCardRemembersTheTurnAndTheZoneItCameFrom)
{
    startGame();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(giant, nullptr);
    EXPECT_TRUE(matches("Creature.ThisTurnEntered", giant));
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Library", giant));
    EXPECT_FALSE(matches("Creature.ThisTurnEnteredFrom_Battlefield", giant));
    EXPECT_FALSE(matches("Creature.!ThisTurnEntered", giant));
    EXPECT_TRUE(matches("Creature.!ThisTurnEnteredFrom_Battlefield", giant));
    Server_Card *onTable = move(players[0], "Test Giant", ZoneNames::HAND, ZoneNames::TABLE);
    ASSERT_NE(onTable, nullptr);
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Hand", onTable));
    EXPECT_FALSE(matches("Creature.ThisTurnEnteredFrom_Library", onTable));
    Server_Card *dead = move(players[0], "Test Giant", ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Battlefield", dead));
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Battlefield,Land", dead));
}

TEST_F(EnteredTest, ACardThatNeverMovedDidNotEnter)
{
    startGame();
    Server_Card *top = zone(players[0], ZoneNames::DECK)->getCards().first();
    EXPECT_FALSE(matches("Card.ThisTurnEntered", top));
    EXPECT_TRUE(matches("Card.!ThisTurnEntered", top));
}

TEST_F(EnteredTest, TheRecordLapsesWhenTheNextTurnBegins)
{
    startGame();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    ASSERT_TRUE(matches("Creature.ThisTurnEntered", giant));
    game->setActivePlayer(1);
    EXPECT_FALSE(matches("Creature.ThisTurnEntered", giant));
    EXPECT_TRUE(matches("Creature.!ThisTurnEntered", giant));
    EXPECT_FALSE(matches("Creature.ThisTurnEnteredFrom_Library", giant));
}

TEST_F(EnteredTest, LastTurnEnteredSeesWhatThePreviousTurnMoved)
{
    startGame();
    // No previous turn yet: nothing entered last turn.
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_Creature"), 0);
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    EXPECT_EQ(evalCount(players[0], "Count$ThisTurnEntered_Battlefield_Creature"), 1);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_Creature"), 0);
    game->setActivePlayer(1);
    EXPECT_EQ(evalCount(players[0], "Count$ThisTurnEntered_Battlefield_Creature"), 0);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_Creature"), 1);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_from_Library_Creature"), 1);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_from_Hand_Creature"), 0);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Graveyard_Creature"), 0);
    EXPECT_EQ(evalCount(players[1], "Count$LastTurnEntered_Battlefield_Creature.YouCtrl"), 0);
    // One more turn and the record is two turns old: LastTurnEntered lapses too.
    game->setActivePlayer(0);
    EXPECT_EQ(evalCount(players[0], "Count$LastTurnEntered_Battlefield_Creature"), 0);
}

TEST_F(EnteredTest, AnUnparsedZoneWordStaysUnsupported)
{
    EXPECT_FALSE(rules::ValidSelector::parse("Creature.ThisTurnEnteredFrom_Nowhere").isSupported());
    EXPECT_TRUE(rules::ValidSelector::parse("Creature.ThisTurnEnteredFrom_Exile+!ThisTurnEntered").isSupported());
}

TEST_F(EnteredTest, TheRecordFollowsTheCardThroughACastAndUndoRestoresIt)
{
    startGame();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_NE(giant, nullptr);
    // Cast it, then resolve it onto the battlefield through the command processor.
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(giant->getId());
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::STACK);
    cmd->set_x(0);
    cmd->set_y(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Hand", giant));
    GameCommand resolveCommand;
    resolveCommand.MutableExtension(Command_ResolveCard::ext)->set_card_id(giant->getId());
    GameEventStorage done;
    ASSERT_EQ(players[0]->processGameCommand(resolveCommand, rc, done), Response::RespOk);
    done.sendToGame(game);
    ASSERT_EQ(giant->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Stack", giant));
    EXPECT_FALSE(matches("Creature.ThisTurnEnteredFrom_Hand", giant));
    // Undoing the resolve puts the spell back on the stack with the record it had there.
    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    Server_Card *spell = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(spell->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Hand", spell));
    EXPECT_FALSE(matches("Creature.ThisTurnEnteredFrom_Battlefield", spell));
}

TEST_F(EnteredTest, TheRecordIsPartOfTheTurnHistoryThatUndoRestores)
{
    startGame();
    const auto before = game->getTurnHistory();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    ASSERT_TRUE(matches("Creature.ThisTurnEnteredFrom_Library", giant));
    // The history before the move is a snapshot the move did not touch; restoring it forgets the entry.
    game->restoreTurnHistory(before, game->getTurnHistoryEpoch());
    EXPECT_FALSE(matches("Creature.ThisTurnEntered", giant));
}

TEST_F(EnteredTest, ATokenEntersFromNoZone)
{
    startGame();
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *token =
        players[0]->createTokenCard(table, {QStringLiteral("Test Bear"), QString()}, 0, 0, QString(), true, ges);
    ASSERT_NE(token, nullptr);
    EXPECT_TRUE(matches("Card.ThisTurnEntered", token));
    EXPECT_FALSE(matches("Card.ThisTurnEnteredFrom_Battlefield", token));
    EXPECT_FALSE(matches("Card.ThisTurnEnteredFrom_Library", token));
}

TEST_F(EnteredTest, TheRecordSurvivesADisconnectAndReconnect)
{
    startGame();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    // The record is server-only (R: no): a client that drops and rejoins is rebuilt from the same server objects.
    players[0]->disconnectClient(uis[0]);
    ResponseContainer resumeRc(0);
    QuietUserInterface rejoined(&server, users[0]);
    rejoined.joinPersistentGames(resumeRc);
    EXPECT_TRUE(matches("Creature.ThisTurnEnteredFrom_Library", giant));
    players[0]->disconnectClient(&rejoined);
}

TEST_F(EnteredTest, ARealForgeSelectorFromTheScriptsIsSupported)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *text :
         {"Creature.ThisTurnEntered", "Creature.OppOwn+ThisTurnEnteredFrom_Battlefield",
          "Creature.nonLand+ThisTurnEntered+!ThisTurnEnteredFrom_Battlefield", "Card.Self+!ThisTurnEntered",
          "Artifact.ThisTurnEnteredFrom_Battlefield,Creature.ThisTurnEnteredFrom_Battlefield"}) {
        EXPECT_TRUE(rules::ValidSelector::parse(QString::fromLatin1(text)).isSupported()) << text;
    }
}

} // namespace
