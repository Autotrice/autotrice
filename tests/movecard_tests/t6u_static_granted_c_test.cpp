/** @file t6u_static_granted_c_test.cpp
 *  @brief u-static-granted-c: `Mode$ DrawFromBottom` (draw from the bottom of the library) is read from the live board,
 *         for the player the static names, and is not read when its parameters do not parse. Made-up cards drive the
 *         mechanics.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_cant_actions.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

const char *kScripts[][2] = {
    {"bottomdrawer", "Name:Test Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
                     "S:Mode$ DrawFromBottom | ValidPlayer$ You | Description$ Draw from the bottom.\n"},
    {"oppbottomdrawer",
     "Name:Test Opp Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
     "S:Mode$ DrawFromBottom | ValidPlayer$ Opponent | Description$ Opponents draw from the bottom.\n"},
    {"anybottomdrawer",
     "Name:Test Any Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
     "S:Mode$ DrawFromBottom | ValidPlayer$ Player | Description$ Everyone draws from the bottom.\n"},
    {"gatedbottomdrawer",
     "Name:Test Gated Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
     "S:Mode$ DrawFromBottom | ValidPlayer$ You | IsPresent$ Card.Self | Description$ While this is here.\n"},
    {"badparambottomdrawer", "Name:Test Bad Param Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
                             "S:Mode$ DrawFromBottom | ValidPlayer$ You | Foo$ Bar\n"},
    {"badplayerbottomdrawer", "Name:Test Bad Player Bottom Drawer\nManaCost:0\nTypes:Creature Test\nPT:1/1\n"
                              "S:Mode$ DrawFromBottom | ValidPlayer$ Nobody\n"},
    // A conspiracy: the extra land play is a static that applies from the command zone.
    {"commandland", "Name:Test Command Land\nManaCost:0\nTypes:Conspiracy\n"
                    "S:Mode$ Continuous | EffectZone$ Command | Affected$ You | AdjustLandPlays$ 1\n"},
    // The same line on a permanent: it names the command zone, so it changes nothing from the battlefield.
    {"tableland", "Name:Test Table Land\nManaCost:0\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | EffectZone$ Command | Affected$ You | AdjustLandPlays$ 1\n"},
    {"plainland", "Name:Test Plain Land\nManaCost:0\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ You | AdjustLandPlays$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        for (const char *name :
             {"Test Bottom Drawer", "Test Opp Bottom Drawer", "Test Any Bottom Drawer", "Test Gated Bottom Drawer",
              "Test Bad Param Bottom Drawer", "Test Bad Player Bottom Drawer", "Test Command Land", "Test Table Land",
              "Test Plain Land"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Cheap", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The static-line reasons of a one-static face.
QStringList staticReasonsOf(const QString &staticLine)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test\nManaCost:0\nTypes:Creature Test\nPT:1/1\nS:") + staticLine + QLatin1Char('\n'));
    return rules::checkSupport(script.faces[0]).vetoReasons;
}

class T6uStaticGrantedCTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    void startGame(bool commanderRules = false)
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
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

    /// Puts a card called @p name from @p player's library onto a zone (the battlefield by default).
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                return dest->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Whether the card @p cardId (unique within one player's zones) is in @p player's hand.
    static bool handHas(Server_Player *player, int cardId)
    {
        for (const Server_Card *card : player->getZones().value(ZoneNames::HAND)->getCards()) {
            if (card->getId() == cardId) {
                return true;
            }
        }
        return false;
    }

    static int topId(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::DECK)->getCards().first()->getId();
    }

    static int bottomId(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::DECK)->getCards().last()->getId();
    }
};

} // namespace

// --- support ---------------------------------------------------------------------------------------------------

TEST(T6uStaticGrantedCSupport, DrawFromBottomIsRead)
{
    EXPECT_TRUE(staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ You")).isEmpty());
    EXPECT_TRUE(staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ Opponent")).isEmpty());
    EXPECT_TRUE(staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ Player")).isEmpty());
    // A condition is the gate's, and the gate is measurable.
    EXPECT_TRUE(
        staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ You | IsPresent$ Card.Self")).isEmpty());
}

TEST(T6uStaticGrantedCSupport, DrawFromBottomKeepsAnUnreadFormManual)
{
    const QStringList badParam = staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ You | Foo$ Bar"));
    EXPECT_TRUE(badParam.filter(QStringLiteral("Foo")).size() > 0) << badParam.join(", ").toStdString();
    const QStringList badPlayer = staticReasonsOf(QStringLiteral("Mode$ DrawFromBottom | ValidPlayer$ Nobody"));
    EXPECT_TRUE(badPlayer.filter(QStringLiteral("Nobody")).size() > 0) << badPlayer.join(", ").toStdString();
}

// --- resolve ---------------------------------------------------------------------------------------------------

TEST_F(T6uStaticGrantedCTest, DrawTakesTheTopCardWithoutTheStatic)
{
    startGame();
    Server_Player *p = players[0];
    const int top = topId(p);
    const int bottom = bottomId(p);
    GameEventStorage ges;
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, top));
    EXPECT_FALSE(handHas(p, bottom));
}

TEST_F(T6uStaticGrantedCTest, DrawTakesTheBottomCardWhileTheStaticApplies)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, QStringLiteral("Test Bottom Drawer")), nullptr);
    ASSERT_TRUE(serverrules::drawsFromBottom(p));
    const int top = topId(p);
    const int bottom = bottomId(p);
    GameEventStorage ges;
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, bottom));
    EXPECT_FALSE(handHas(p, top));
}

TEST_F(T6uStaticGrantedCTest, TheStaticNamesThePlayerItAffects)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    // `ValidPlayer$ Opponent` on A's permanent is B, not A.
    ASSERT_NE(put(p, QStringLiteral("Test Opp Bottom Drawer")), nullptr);
    const int myTop = topId(p);
    const int oppBottom = bottomId(opponent);
    GameEventStorage ges;
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, myTop));
    ASSERT_EQ(opponent->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(opponent, oppBottom));
}

TEST_F(T6uStaticGrantedCTest, AFailedConditionLeavesTheDrawOnTop)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *gated = put(p, QStringLiteral("Test Gated Bottom Drawer"));
    ASSERT_NE(gated, nullptr);
    // The gate is `IsPresent$ Card.Self`: it holds while the permanent is on the battlefield ...
    const int bottomWhileGated = bottomId(p);
    GameEventStorage ges;
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, bottomWhileGated));
    // ... and stops holding once it leaves.
    Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
    Server_CardZone *grave = p->getZones().value(ZoneNames::GRAVE);
    CardToMove move;
    move.set_card_id(gated->getId()); // the battlefield is a visible zone: cards are addressed by id
    ASSERT_EQ(p->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
    const int topAfter = topId(p);
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, topAfter));
}

TEST_F(T6uStaticGrantedCTest, ACommandZoneLandPlayStaticAddsAPlay)
{
    startGame(true); // the command zone exists in a commander game
    Server_Player *p = players[0];
    EXPECT_EQ(serverrules::maxLandPlays(game, p->getPlayerId()), 1);
    ASSERT_NE(p->getZones().value(ZoneNames::COMMAND, nullptr), nullptr);
    // The conspiracy is in the command zone, where its `EffectZone$ Command` line applies.
    ASSERT_NE(put(p, QStringLiteral("Test Command Land"), ZoneNames::COMMAND), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, p->getPlayerId()), 2);
    // A permanent with the same line changes nothing: that line names the command zone.
    ASSERT_NE(put(p, QStringLiteral("Test Table Land")), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, p->getPlayerId()), 2);
}

TEST_F(T6uStaticGrantedCTest, ABattlefieldLandPlayStaticAddsAPlay)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, QStringLiteral("Test Plain Land")), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, p->getPlayerId()), 2);
}

TEST_F(T6uStaticGrantedCTest, AnUnreadParamAppliesNothing)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, QStringLiteral("Test Bad Param Bottom Drawer")), nullptr);
    const int top = topId(p);
    GameEventStorage ges;
    ASSERT_EQ(p->drawCards(ges, 1), Response::RespOk);
    EXPECT_TRUE(handHas(p, top));
}
