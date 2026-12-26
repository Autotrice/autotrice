/** @file t8_809b_restart_request_keep_cards_test.cpp
 *  @brief beginNewGame(&request) is a restart: kept cards leave the rebuilt library and enter the activator's
 *         battlefield as new objects (owner kept), the activator goes first with no d20, and seats stay put.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_restart.h"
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

constexpr int kPlayers = 4;

std::string makeDeck(int relics, bool commander = false)
{
    DeckList deck;
    if (commander) {
        deck.addCard("Chief", "side");
    }
    for (int i = 0; i < 30 - relics; ++i) {
        deck.addCard("Forest", "main");
    }
    for (int i = 0; i < relics; ++i) {
        deck.addCard("Relic", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RestartKeepTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("relic", "Name:Relic\nManaCost:2\nTypes:Artifact\n"
                                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                          "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ Draw.\n"
                                          "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        for (int i = 0; i < kPlayers; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = true,
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < kPlayers; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(i == 1 ? 2 : 0, i == 3));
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

    int count(Server_Player *player, const char *zoneName, const QString &name) const
    {
        int n = 0;
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        for (const Server_Card *c : z ? z->getCards() : QList<Server_Card *>()) {
            n += c->getName() == name;
        }
        return n;
    }

    RestartRequest relicRestart(int activator, int owner) const
    {
        RestartRequest request;
        request.activatorId = activator;
        request.keep.append(RestartKeep{owner, CardRef{QStringLiteral("Relic"), QString()}});
        return request;
    }

    int cardsIn(Server_Player *player, const char *zoneName) const
    {
        Server_CardZone *z = player->getZones().value(zoneName, nullptr);
        return z ? z->getCards().size() : -1;
    }
};
} // namespace

TEST_F(RestartKeepTest, KeptCardLeavesTheRebuiltLibraryOnce)
{
    ASSERT_EQ(count(players[1], "deck", "Relic") + count(players[1], "hand", "Relic"), 2);
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    // 30 cards minus the one kept; the other Relic copy stays in the deck list's library or opening hand.
    EXPECT_EQ(cardsIn(players[1], "deck") + cardsIn(players[1], "hand"), 29);
    EXPECT_EQ(count(players[1], "deck", "Relic") + count(players[1], "hand", "Relic"), 1);
    EXPECT_EQ(count(players[0], "table", "Relic"), 1);
    EXPECT_EQ(cardsIn(players[0], "deck") + cardsIn(players[0], "hand"), 30);
}

TEST_F(RestartKeepTest, ActivatorGoesFirstWithNoRollAndSeatsStay)
{
    QList<int> before;
    for (auto *p : players) {
        before.append(p->getPlayerId());
    }
    const QList<int> seatsBefore = game->getPlayers().keys();
    const RestartRequest request = relicRestart(2, 1);

    game->beginNewGame(&request);

    EXPECT_EQ(game->getActivePlayer(), 2);
    EXPECT_EQ(game->getTurnNumber(), 1);
    EXPECT_EQ(game->getPlayers().keys(), seatsBefore);
}

TEST_F(RestartKeepTest, KeptCardIsANewObjectOnTheActivatorsTableOwnedByItsOwner)
{
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    Server_CardZone *table = players[0]->getZones().value("table");
    ASSERT_EQ(table->getCards().size(), 1);
    const Server_Card *card = table->getCards().first();
    EXPECT_EQ(card->getName(), QStringLiteral("Relic"));
    EXPECT_EQ(card->getOwnerPlayerId(), players[1]->getPlayerId());
    EXPECT_EQ(count(players[1], "table", "Relic"), 0);
    EXPECT_EQ(cardsIn(players[1], "table"), 0);
}

TEST_F(RestartKeepTest, KeptCardNoDeckListHadStaysAnyway)
{
    RestartRequest request;
    request.activatorId = 0;
    request.keep.append(RestartKeep{3, CardRef{QStringLiteral("Outsider"), QString()}});

    game->beginNewGame(&request);

    EXPECT_EQ(count(players[0], "table", "Outsider"), 1);
    EXPECT_EQ(cardsIn(players[3], "deck") + cardsIn(players[3], "hand"), 30);
}

TEST_F(RestartKeepTest, KeptCardsEnterTriggerIsOffered)
{
    const RestartRequest request = relicRestart(0, 1);

    game->beginNewGame(&request);

    bool offered = game->hasPendingTriggerEvents();
    for (auto *p : players) {
        offered = offered || cardsIn(p, "stack") > 0;
    }
    EXPECT_TRUE(offered);
}

TEST_F(RestartKeepTest, KeptCommanderStaysRegisteredWithoutDanglingPointers)
{
    // Player 3's sideboard holds Chief, the commander.
    ASSERT_EQ(players[3]->getCommanders().size(), 1);

    // No manual clearZones(): a restart runs on players still in the game, so beginNewGame clears them itself.
    RestartRequest request;
    request.activatorId = 0;
    request.keep.append(RestartKeep{3, CardRef{QStringLiteral("Chief"), QString()}});
    game->beginNewGame(&request);

    ASSERT_EQ(players[3]->getCommanders().size(), 1);
    const Server_Card *commander = players[3]->getCommanders().first();
    EXPECT_TRUE(commander->isCommander());
    EXPECT_EQ(commander->getZone()->getName(), QStringLiteral("table"));
    EXPECT_EQ(count(players[3], "command", "Chief"), 0);
    EXPECT_EQ(count(players[0], "table", "Chief"), 1);
}

TEST_F(RestartKeepTest, RestartRebuildsPlayersStillInTheGame)
{
    // Mid-game state that a restart must not carry over: a life total and a stale card id counter.
    Server_Counter *life = players[1]->getCounters().value(0);
    ASSERT_NE(life, nullptr);
    (void)life->setCount(3);
    const int countersBefore = players[1]->getCounters().size();

    const RestartRequest request = relicRestart(0, 1);
    game->beginNewGame(&request);

    ASSERT_NE(players[1]->getCounters().value(0), nullptr);
    EXPECT_NE(players[1]->getCounters().value(0)->getCount(), 3);
    EXPECT_EQ(players[1]->getCounters().size(), countersBefore);
    EXPECT_EQ(cardsIn(players[1], "deck") + cardsIn(players[1], "hand"), 29);
}

TEST_F(RestartKeepTest, OwnerActivatorNotesTheEnterOnce)
{
    const RestartRequest request = relicRestart(1, 1);

    game->beginNewGame(&request);

    // One Entered event for the one Relic: a duplicate would offer its draw trigger twice.
    int offers = 0;
    for (auto *p : players) {
        offers += cardsIn(p, "stack");
    }
    EXPECT_LE(offers, 1);
}
