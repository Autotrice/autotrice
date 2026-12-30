/** @file live_opponents_test.cpp
 *  @brief serverrules::liveOpponents: every player still in the game except the given one (CR 800.4a: a player who
 * left the game is no opponent), and the opponent pick an UnlessCost GainLife needs.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_unless_cost.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>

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

class LiveOpponentsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        DeckList deck;
        for (int i = 0; i < 40; ++i) {
            deck.addCard("Forest", "main");
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void concede(Server_Player *player)
    {
        GameEventStorage ges;
        Command_Concede cmd;
        ASSERT_EQ(player->cmdConcede(cmd, rc, ges), Response::RespOk);
        ASSERT_TRUE(player->getConceded());
    }
};

TEST_F(LiveOpponentsTest, EveryoneButThePlayerWhileNobodyHasLeft)
{
    const QList<Server_Player *> opponents = serverrules::liveOpponents(game, players[0]);
    ASSERT_EQ(opponents.size(), 2);
    EXPECT_FALSE(opponents.contains(players[0]));
    EXPECT_TRUE(opponents.contains(players[1]));
    EXPECT_TRUE(opponents.contains(players[2]));
}

TEST_F(LiveOpponentsTest, ACededPlayerIsNoOpponent)
{
    concede(players[1]);
    const QList<Server_Player *> opponents = serverrules::liveOpponents(game, players[0]);
    ASSERT_EQ(opponents.size(), 1);
    EXPECT_EQ(opponents.first(), players[2]);
    EXPECT_EQ(serverrules::livePlayers(game).size(), 2);
}

TEST_F(LiveOpponentsTest, UnlessGainLifeNeedsAnOpponentStillInTheGame)
{
    rules::CostPart part;
    part.kind = QStringLiteral("GainLife");
    const rules::CardScriptLibrary library;
    EXPECT_TRUE(unlessOnePartPayable(part, library, players[0], players[0], nullptr));
    concede(players[1]);
    EXPECT_TRUE(unlessOnePartPayable(part, library, players[0], players[0], nullptr));
    players[2]->setConceded(true); // the last concede would end the game, so mark the seat directly
    EXPECT_FALSE(unlessOnePartPayable(part, library, players[0], players[0], nullptr));
}

} // namespace
