/** @file t8_809a_begin_new_game_extract_test.cpp
 *  @brief beginNewGame(nullptr) is the game start proper: a second call rebuilds zones and turn, and
 *         resetRulesForNewGame drops lingering rules state (effect statics, offered trigger events, spell counts).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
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
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BeginNewGameTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    int cardsIn(Server_Player *player, const char *zoneName) const
    {
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        return z ? z->getCards().size() : -1;
    }
};
} // namespace

TEST_F(BeginNewGameTest, NullKeepStartMatchesTheOldStart)
{
    ASSERT_EQ(game->getTurnNumber(), 1);
    const int deckSize = cardsIn(players[0], "deck") + cardsIn(players[0], "hand");
    ASSERT_EQ(deckSize, 30);

    game->beginNewGame(nullptr);
    game->beginNewGame(nullptr);

    EXPECT_TRUE(game->getGameStarted());
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_TRUE(game->getStackOrder().isEmpty());
    for (auto *player : players) {
        EXPECT_EQ(cardsIn(player, "deck") + cardsIn(player, "hand"), 30);
        EXPECT_EQ(cardsIn(player, "table"), 0);
        EXPECT_EQ(cardsIn(player, "stack"), 0);
    }
}

TEST_F(BeginNewGameTest, ResetClearsLingeringRulesState)
{
    EffectStatic lingering;
    game->addEffectStatic(lingering);
    game->setTriggerEvents({TriggerEvent{}});
    ASSERT_FALSE(game->getEffectStatics().isEmpty());
    ASSERT_TRUE(game->hasPendingTriggerEvents());

    game->beginNewGame(nullptr);

    EXPECT_TRUE(game->getEffectStatics().isEmpty());
    EXPECT_FALSE(game->hasPendingTriggerEvents());
    EXPECT_EQ(game->spellsCastThisGame(0), 0);
}

TEST_F(BeginNewGameTest, ResetClearsTurnDirectionAndPlayPermissions)
{
    game->reverseTurnOrder();
    game->getPlayBook().addCastKeyword(serverrules::CastKeyword{});
    ASSERT_TRUE(game->isTurnOrderReversed());
    ASSERT_FALSE(game->getPlayBook().allCastKeywords().isEmpty());

    game->beginNewGame(nullptr);

    EXPECT_FALSE(game->isTurnOrderReversed());
    EXPECT_TRUE(game->getPlayBook().allCastKeywords().isEmpty());
}

TEST_F(BeginNewGameTest, ResetClearsTheHandSizeHoldAndPhaseOfTheGameBefore)
{
    const int active = game->getActivePlayer();
    GameEventStorage ges;
    players[active]->drawCards(ges, 9);
    game->nextTurn();
    ASSERT_EQ(game->handSizeHeldPlayer(), active);

    game->beginNewGame(nullptr);

    EXPECT_EQ(game->handSizeHeldPlayer(), -1);
    EXPECT_EQ(game->getTurnNumber(), 1);
}
