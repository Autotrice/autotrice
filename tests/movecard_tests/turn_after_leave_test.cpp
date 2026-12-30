/** @file turn_after_leave_test.cpp
 *  @brief The turn passes to the seat after the one that left (in the turn direction), not back to the first seat;
 *         SetActivePhase rejects a phase past the end step.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/utility/game_role_info.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

class TurnAfterLeaveTest : public ::testing::Test
{
protected:
    static constexpr int kSeats = 4;
    LowestRng testRng;
    FakeServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[kSeats];
    QuietUserInterface *uis[kSeats] = {};
    Server_Game *game = nullptr;
    Server_Player *players[kSeats] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (int i = 0; i < kSeats; ++i) {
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
                          .maxPlayers = kSeats,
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
                          .automateCardEffects = false};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        DeckList deck;
        for (int i = 0; i < 30; ++i) {
            deck.addCard("Test Bear", "main");
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kSeats; ++i) {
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
        keepAllOpeningHands(game);
    }

    /// Makes @p seat the active player, lets it leave, and returns who has the turn.
    int activeAfterLeaving(int seat)
    {
        game->setActivePlayer(seat);
        EXPECT_EQ(game->getActivePlayer(), seat);
        game->removeParticipant(players[seat], Event_Leave::USER_LEFT);
        return game->getActivePlayer();
    }
};

TEST_F(TurnAfterLeaveTest, TurnPassesToTheSeatAfterTheLeaver)
{
    startGame();
    EXPECT_EQ(activeAfterLeaving(2), 3);
}

TEST_F(TurnAfterLeaveTest, LastSeatLeavingWrapsToTheFirst)
{
    startGame();
    EXPECT_EQ(activeAfterLeaving(3), 0);
}

TEST_F(TurnAfterLeaveTest, ReversedOrderPassesToTheSeatBeforeTheLeaver)
{
    startGame();
    game->reverseTurnOrder();
    EXPECT_EQ(activeAfterLeaving(2), 1);
}

TEST_F(TurnAfterLeaveTest, SetActivePhaseRejectsAPhasePastTheEndStep)
{
    startGame();
    game->setActivePlayer(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_SetActivePhase cmd;
    cmd.set_phase(11);
    EXPECT_EQ(players[0]->cmdSetActivePhase(cmd, rc, ges), Response::RespInvalidData);
    cmd.set_phase(10);
    EXPECT_EQ(players[0]->cmdSetActivePhase(cmd, rc, ges), Response::RespOk);
}

} // namespace
