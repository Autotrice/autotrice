/** @file turn_autoadvance_test.cpp
 *  @brief A new turn runs untap, upkeep and draw by itself up to main 1 (the server draws the turn's card), stops where
 *         something waits or a player has a stop, and continues once that is cleared.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr;

namespace
{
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"keeper", "Name:Test Keeper\nManaCost:2\nTypes:Artifact\nT:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | "
               "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"thrasher", "Name:Test Thrasher\nManaCost:2 U\nTypes:Creature Horror\nPT:1/1\n"
                 "T:Mode$ Untaps | ValidCard$ Permanent.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Keeper", "main");
    deck.addCard("Test Thrasher", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kUpkeep = 1;
constexpr int kDraw = 2;
constexpr int kMain1 = 3;
constexpr int kEndStep = 10;

class TurnAutoAdvance : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(int count = 3, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = count,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ResponseContainer rc(0);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode passTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return run(player, command);
    }

    Response::ResponseCode setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        return run(player, command);
    }

    static int handSize(const Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Puts the first card named @p name from the library onto @p player's battlefield.
    void putOnTable(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, deck, {&move}, player->getZones().value(ZoneNames::TABLE), 0, 0),
                          Response::RespOk);
                return;
            }
        }
        FAIL() << "no " << name.toStdString();
    }

    Server_Card *onTable(Server_Player *player, const QString &name) const
    {
        for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    const Server_Card *offeredTrigger(Server_Player *player) const
    {
        for (const Server_Card *c : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger()) {
                return c;
            }
        }
        return nullptr;
    }

    /// The untap-all an old client still sends right after Command_NextTurn.
    Response::ResponseCode untapAll(Server_Player *player)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(-1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("0");
        return run(player, command);
    }

    Response::ResponseCode resolve(Server_Player *player, const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return run(player, command);
    }
};

TEST_F(TurnAutoAdvance, NewTurnRunsToMain1AndDrawsOneCard)
{
    startGame();
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(game->getActivePhase(), kMain1);
    EXPECT_EQ(handSize(players[1]), before + 1);
}

TEST_F(TurnAutoAdvance, UpkeepTriggerHoldsThenResolvingContinuesToMain1WithTheDraw)
{
    startGame();
    putOnTable(players[1], "Test Keeper");
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kUpkeep);
    EXPECT_EQ(handSize(players[1]), before);
    const Server_Card *offered = offeredTrigger(players[1]);
    ASSERT_NE(offered, nullptr);
    ASSERT_EQ(resolve(players[1], offered), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kMain1);
    EXPECT_EQ(handSize(players[1]), before + 1);
}

TEST_F(TurnAutoAdvance, AStopOnUpkeepHoldsThereWithoutDrawing)
{
    startGame();
    game->setActivePhase(kEndStep); // a pass from earlier would halt at the stop in this turn first
    game->setPhaseStops(2, 1u << kUpkeep);
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kUpkeep);
    EXPECT_EQ(handSize(players[1]), before);
    // Stepping on by hand into the draw step draws the turn's card and goes on to main 1.
    ASSERT_EQ(setPhase(players[1], kDraw), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before + 1);
    EXPECT_EQ(game->getActivePhase(), kMain1);
}

TEST_F(TurnAutoAdvance, AStopOnTheDrawStepDrawsAndHoldsThere)
{
    startGame();
    game->setActivePhase(kEndStep);
    game->setPhaseStops(2, 1u << kDraw);
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kDraw);
    EXPECT_EQ(handSize(players[1]), before + 1);
}

TEST_F(TurnAutoAdvance, WithoutAutomationNothingAdvances)
{
    startGame(3, false);
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePlayer(), 1);
    EXPECT_EQ(game->getActivePhase(), 0);
    EXPECT_EQ(handSize(players[1]), before);
}

TEST_F(TurnAutoAdvance, FirstTurnDrawIsSkippedInTwoPlayerGamesOnly)
{
    startGame(2);
    const int before = handSize(players[0]);
    ASSERT_EQ(setPhase(players[0], kDraw), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before);
    EXPECT_EQ(game->getActivePhase(), kMain1);
}

TEST_F(TurnAutoAdvance, FirstTurnDrawHappensInMultiplayerGames)
{
    startGame(3);
    const int before = handSize(players[0]);
    ASSERT_EQ(setPhase(players[0], kDraw), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before + 1);
}

TEST_F(TurnAutoAdvance, UndoDrawStillWorksAfterTheHopToMain1)
{
    startGame();
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    ASSERT_EQ(handSize(players[1]), before + 1);
    GameCommand command;
    command.MutableExtension(Command_UndoDraw::ext);
    ASSERT_EQ(run(players[1], command), Response::RespOk);
    EXPECT_EQ(handSize(players[1]), before);
}

TEST_F(TurnAutoAdvance, SteppingBackIntoTheDrawStepDoesNotDrawAgain)
{
    startGame();
    const int before = handSize(players[1]);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    ASSERT_EQ(setPhase(players[1], kDraw), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), kDraw);
    EXPECT_EQ(handSize(players[1]), before + 1);
}
} // namespace

// #2013: the server untaps the active player's permanents in the untap step, so the upkeep already sees them untapped.
TEST_F(TurnAutoAdvance, TheUntapStepUntapsBeforeUpkeepTriggersAreOffered)
{
    startGame();
    putOnTable(players[1], "Test Keeper");
    putOnTable(players[1], "Forest");
    putOnTable(players[1], "Test Bear");
    Server_Card *forest = onTable(players[1], "Forest");
    Server_Card *bear = onTable(players[1], "Test Bear");
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(bear, nullptr);
    forest->setTapped(true);
    bear->setTapped(true);
    bear->setDoesntUntap(true);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), kUpkeep) << "the upkeep trigger holds the turn there";
    EXPECT_FALSE(forest->getTapped());
    EXPECT_TRUE(bear->getTapped()) << "a permanent that doesn't untap stays tapped";
}

TEST_F(TurnAutoAdvance, OnlyTheActivePlayerUntaps)
{
    startGame();
    putOnTable(players[2], "Forest");
    Server_Card *forest = onTable(players[2], "Forest");
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_TRUE(forest->getTapped());
}

TEST_F(TurnAutoAdvance, WithoutAutomationTheServerLeavesUntappingToThePlayer)
{
    startGame(3, false);
    putOnTable(players[1], "Forest");
    Server_Card *forest = onTable(players[1], "Forest");
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_TRUE(forest->getTapped());
}

TEST_F(TurnAutoAdvance, TheCapabilityTellsClientsTheServerRunsTheTurnStart)
{
    const quint64 bit = serverrules::capabilityBit(serverrules::CapTurnStartSteps);
    EXPECT_TRUE(serverrules::rulesCapabilities(nullptr, true) & bit);
    EXPECT_FALSE(serverrules::rulesCapabilities(nullptr, false) & bit);
}

// #2013: each permanent the untap step untaps "becomes untapped", as with a player's own untap-all.
TEST_F(TurnAutoAdvance, TheUntapStepSetsOffBecomesUntappedTriggers)
{
    startGame();
    putOnTable(players[1], "Test Thrasher");
    putOnTable(players[1], "Forest");
    Server_Card *forest = onTable(players[1], "Forest");
    ASSERT_NE(forest, nullptr);
    forest->setTapped(true);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_NE(offeredTrigger(players[1]), nullptr) << "the Forest becoming untapped sets off the trigger";
}

// #2013: an old client still sends its own untap-all after Command_NextTurn. That echo must not untap what the
// server's untap step kept tapped (here a spent "doesn't untap next time" mark), but it still untaps the rest.
TEST_F(TurnAutoAdvance, AnOldClientsUntapAllEchoKeepsWhatTheUntapStepKeptTapped)
{
    startGame();
    putOnTable(players[1], "Forest");
    Server_Card *marked = onTable(players[1], "Forest");
    ASSERT_NE(marked, nullptr);
    marked->setTapped(true);
    marked->setDoesntUntap(true);
    marked->setDoesntUntapOnce(true);
    ASSERT_EQ(passTurn(players[0]), Response::RespOk);
    ASSERT_TRUE(marked->getTapped()) << "the untap step spends the mark and leaves it tapped";
    ASSERT_FALSE(marked->getDoesntUntapOnce());
    putOnTable(players[1], "Forest");
    Server_Card *tappedSince = nullptr;
    for (Server_Card *c : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Forest") && c != marked) {
            tappedSince = c;
        }
    }
    ASSERT_NE(tappedSince, nullptr);
    tappedSince->setTapped(true);
    ASSERT_EQ(untapAll(players[1]), Response::RespOk);
    EXPECT_TRUE(marked->getTapped()) << "the echo leaves the kept permanent tapped";
    EXPECT_FALSE(tappedSince->getTapped()) << "a permanent tapped after the untap step still untaps";
    ASSERT_EQ(untapAll(players[1]), Response::RespOk);
    EXPECT_FALSE(marked->getTapped()) << "only the first untap-all is taken as the echo";
}
