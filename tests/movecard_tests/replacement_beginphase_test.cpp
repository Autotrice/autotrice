/** @file replacement_beginphase_test.cpp
 *  @brief BeginPhase replacement: skip a step: BeginPhase replacement: skip a step
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    {"skipdraw", "Name:Test Skip Draw\nManaCost:2\nTypes:Enchantment\n"
                 "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | Skip$ True\n"},
    {"skipupkeep", "Name:Test Skip Upkeep\nManaCost:2\nTypes:Enchantment\n"
                   "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ NoSuchPhaseAtAll | Skip$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Skip Draw", "main");
        deck.addCard("Test Skip Upkeep", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplacementBeginphaseTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ReplacementBeginphaseTest, SkipDrawStepOfController)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(active, nullptr);
    ASSERT_NE(put(active, "Test Skip Draw"), nullptr);
    game->setActivePhase(1);
    const int before = game->gapRecorder().total();
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 3) << "the controller's draw step is skipped";
    EXPECT_EQ(game->gapRecorder().total(), before) << "a supported skip line records no gap";
}

TEST_F(ReplacementBeginphaseTest, StandingSkipSkipsEveryTurn)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(active, nullptr);
    ASSERT_NE(put(active, "Test Skip Draw"), nullptr);
    for (int round = 0; round < 2; ++round) {
        game->setActivePhase(1);
        game->setActivePhase(2);
        EXPECT_EQ(game->getActivePhase(), 3) << "round " << round;
    }
}

TEST_F(ReplacementBeginphaseTest, OtherPlayersDrawStepStays)
{
    startGame();
    Server_Player *other = nullptr;
    for (Server_Player *p : players) {
        if (p->getPlayerId() != game->getActivePlayer()) {
            other = p;
            break;
        }
    }
    ASSERT_NE(other, nullptr);
    ASSERT_NE(put(other, "Test Skip Draw"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2) << "\"your draw step\" is its controller's draw step only";
}

TEST_F(ReplacementBeginphaseTest, QueuedSkipStaysWhenTheLineSkips)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Skip Draw"), nullptr);
    game->addPhaseSkip(active->getPlayerId(), 2, 2, Server_Game::PhaseSkipSpan::NextOne);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 3);
    EXPECT_EQ(game->getPhaseSkipCount(active->getPlayerId()), 1) << "the line, not the queued skip, was used";
}

TEST_F(ReplacementBeginphaseTest, UnsupportedPhaseFormStillRefusesAndRecordsGap)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Skip Upkeep"), nullptr);
    game->addPhaseSkip(active->getPlayerId(), 2, 2, Server_Game::PhaseSkipSpan::NextOne);
    const int before = game->gapRecorder().total();
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2) << "a skip of an unknown phase is not automated, so the queued skip is held back";
    EXPECT_GT(game->gapRecorder().total(), before);
}

TEST_F(ReplacementBeginphaseTest, AutomationOffDoesNotSkip)
{
    startGame(false, false);
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Skip Draw"), nullptr);
    game->setActivePhase(1);
    game->setActivePhase(2);
    EXPECT_EQ(game->getActivePhase(), 2);
}

TEST_F(ReplacementBeginphaseTest, AutoPassStepsDoesNotRefuseSupportedSkipLine)
{
    startGame();
    Server_Player *active = qobject_cast<Server_Player *>(game->getPlayer(game->getActivePlayer()));
    ASSERT_NE(put(active, "Test Skip Draw"), nullptr);
    const int before = game->gapRecorder().total();
    GameEventStorage ges;
    game->autoPassSteps(ges, true);
    EXPECT_EQ(game->gapRecorder().total(), before);
}

} // namespace
