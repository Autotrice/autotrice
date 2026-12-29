/** @file player_statics_test.cpp
 *  @brief M2-3: player keywords from statics with You/Player subjects (17 cards): M2-3: player keywords from statics
 * with You/Player subjects (17 cards) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_target.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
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

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"zap", "Name:Test Zap\nManaCost:1\nTypes:Instant\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ You,Creature.YouCtrl | AddKeyword$ Hexproof | Description$ x\n"},
    {"orb", "Name:Test Orb\nManaCost:2\nTypes:Artifact\n"
            "S:Mode$ Continuous | Affected$ Player | AddKeyword$ UntapAdjust:Artifact:1 | Description$ x\n"},
    {"idol", "Name:Test Idol\nManaCost:2\nTypes:Artifact\n"
             "S:Mode$ Continuous | Affected$ Player.Opponent | AddKeyword$ UntapAdjust:Permanent:1 | Description$ x\n"},
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Zap", "main");
        deck.addCard("Test Warden", "main");
        deck.addCard("Test Orb", "main");
        deck.addCard("Test Idol", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Rock", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PlayerStaticsTest : public ::testing::Test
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
};

TEST_F(PlayerStaticsTest, MixedYouSubjectGivesThePlayerHexproofAndTheCreatures)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Warden"), nullptr);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    EXPECT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[1]).isEmpty())
        << "the opponent can't target the player";
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[1], zap, players[1]).isEmpty())
        << "hexproof does not stop its own player";
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[2]).isEmpty());
}

TEST_F(PlayerStaticsTest, MixedYouSubjectEndsWhenTheSourceLeaves)
{
    startGame();
    Server_Card *ward = put(players[1], "Test Warden");
    ASSERT_NE(ward, nullptr);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    ASSERT_FALSE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[1]).isEmpty());
    Server_Card *grave = put(players[1], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(grave, nullptr);
    CardToMove move;
    move.set_card_id(ward->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[1]).isEmpty());
}

TEST_F(PlayerStaticsTest, MixedYouSubjectDoesNothingWithAutomationOff)
{
    startGame(false, false);
    ASSERT_NE(put(players[1], "Test Warden"), nullptr);
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_NE(zap, nullptr);
    EXPECT_TRUE(serverrules::cantTargetPlayerRefusal(game, server.library, players[0], zap, players[1]).isEmpty());
}

TEST_F(PlayerStaticsTest, UntapAdjustHoldsTappedArtifactsBeyondTheLimit)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Orb"), nullptr);
    Server_Card *a = put(players[1], "Test Rock");
    Server_Card *b = put(players[1], "Test Rock");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(a && b && bear);
    for (Server_Card *card : {a, b, bear}) {
        card->setTapped(true);
    }
    game->setActivePlayer(1);
    EXPECT_TRUE(a->getDoesntUntap());
    EXPECT_TRUE(b->getDoesntUntap());
    EXPECT_FALSE(bear->getDoesntUntap()) << "creatures are not artifacts";
    game->setActivePhase(1); // the untap step is over
    EXPECT_FALSE(a->getDoesntUntap());
    EXPECT_FALSE(b->getDoesntUntap());
}

TEST_F(PlayerStaticsTest, UntapAdjustHoldsNothingWithinTheLimit)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Orb"), nullptr);
    Server_Card *a = put(players[1], "Test Rock");
    ASSERT_NE(a, nullptr);
    a->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_FALSE(a->getDoesntUntap());
}

TEST_F(PlayerStaticsTest, UntapAdjustOpponentsOnlyLeavesItsControllerAlone)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Idol"), nullptr);
    Server_Card *a = put(players[0], "Test Rock");
    Server_Card *b = put(players[0], "Test Rock");
    Server_Card *c = put(players[1], "Test Rock");
    Server_Card *d = put(players[1], "Test Rock");
    ASSERT_TRUE(a && b && c && d);
    for (Server_Card *card : {a, b, c, d}) {
        card->setTapped(true);
    }
    game->setActivePlayer(0);
    EXPECT_FALSE(a->getDoesntUntap());
    EXPECT_FALSE(b->getDoesntUntap());
    game->setActivePhase(1);
    game->setActivePlayer(1);
    EXPECT_TRUE(c->getDoesntUntap());
    EXPECT_TRUE(d->getDoesntUntap());
}

TEST_F(PlayerStaticsTest, UntapAdjustDoesNothingWithAutomationOff)
{
    startGame(false, false);
    ASSERT_NE(put(players[0], "Test Orb"), nullptr);
    Server_Card *a = put(players[1], "Test Rock");
    Server_Card *b = put(players[1], "Test Rock");
    ASSERT_TRUE(a && b);
    a->setTapped(true);
    b->setTapped(true);
    game->setActivePlayer(1);
    EXPECT_FALSE(a->getDoesntUntap());
    EXPECT_FALSE(b->getDoesntUntap());
}

} // namespace
