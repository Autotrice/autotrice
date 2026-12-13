/** @file grant_static_server_test.cpp
 *  @brief GRANT-STATIC: a static another permanent grants (`AddStaticAbility$`, keywords and P/T) is read as the
 *         receiver's own. Names and SVars come from the grantor's face; "Self", "You" and "Equipped" in the granted
 *         line mean the receiver's, while the outer gate and selector are judged with the grantor as the source.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kSliver = "Name:Test Sliver\nManaCost:1 G\nTypes:Creature Sliver\nPT:2/2\n";
// +2/+0 while an opponent controls a creature (PresentPlayer$ Opponent).
const char *kWatcher =
    R"(Name:Test Watcher
ManaCost:2
Types:Creature Bird
PT:1/1
S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | IsPresent$ Creature | PresentPlayer$ Opponent | PresentCompare$ GE1
)";
// Flying while its controller has 3 or fewer cards in hand.
const char *kLurker =
    R"(Name:Test Lurker
ManaCost:2
Types:Creature Bird
PT:1/1
S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying | IsPresent$ Card | PresentZone$ Hand | PresentPlayer$ You | PresentCompare$ LE3
)";
// Slivers get +1/+1 while an opponent controls a creature.
const char *kGranter =
    R"(Name:Test Granter
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | IsPresent$ Creature | PresentPlayer$ Opponent | PresentCompare$ GE1 | AddStaticAbility$ GST
SVar:GST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 1
)";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Sliver", "Test Sliver", "Test Watcher", "Test Watcher", "Test Lurker",
          "Test Granter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class StaticGateServerTest : public ::testing::Test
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
        server.library.addScript("bear", kBear);
        server.library.addScript("sliver", kSliver);
        server.library.addScript("watcher", kWatcher);
        server.library.addScript("lurker", kLurker);
        server.library.addScript("granter", kGranter);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("swamp", "Name:Swamp\nTypes:Basic Land Swamp\n");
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

    void startGame()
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
                          .commanderRules = false,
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
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves @p card to @p to (a table card is addressed by id).
    static void moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, player->getZones().value(to), 0, 0), Response::RespOk);
    }

    /// Both P/T statics and the keyword walk, as the server runs them after a change.
    QSet<const Server_Card *> recompute()
    {
        QSet<const Server_Card *> uncertain;
        GameEventStorage ges;
        recomputePtStatics(game, server.library, ges, &uncertain);
        QSet<const Server_Card *> creatures; // a land has no P/T, which the server also counts as unknown
        for (const Server_Card *card : uncertain) {
            if (card->getName().startsWith(QLatin1String("Test Bear")) ||
                card->getName().startsWith(QLatin1String("Test Sliver"))) {
                creatures.insert(card);
            }
        }
        return creatures;
    }

    bool has(const Server_Card *card, const char *keyword) const
    {
        return grantedKeywordsOf(game, server.library, card).keywords.contains(QString::fromLatin1(keyword));
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
    }
};

TEST_F(StaticGateServerTest, OpponentPresenceSwitchesPtBothWays)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_TRUE(watcher);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1"));
    // Your own creature is not an opponent's: still off.
    ASSERT_TRUE(put(players[0], "Test Bear", ZoneNames::TABLE));
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1"));
    // Any one of the two opponents turns it on, the other leaving does not turn it off.
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear1 && bear2);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("3/1"));
    moveTo(players[1], bear1, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("3/1"));
    moveTo(players[2], bear2, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1")); // and back off, sent to clients
}

TEST_F(StaticGateServerTest, ControlChangeMovesTheOpponentView)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(watcher && bear);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("3/1"));
    // The bear changes hands: no opponent of the watcher's controller controls a creature any more.
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::TABLE),
                                   0, 0),
              Response::RespOk);
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1"));
}

TEST_F(StaticGateServerTest, FaceDownSourceGivesNothing)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_TRUE(watcher);
    ASSERT_TRUE(put(players[1], "Test Bear", ZoneNames::TABLE));
    recompute();
    EXPECT_EQ(watcher->getPT(), QStringLiteral("3/1"));
    watcher->setFaceDown(true);
    recompute();
    EXPECT_NE(watcher->getPT(), QStringLiteral("3/1"));
}

TEST_F(StaticGateServerTest, HandSizeGateSwitchesKeywordWithoutLeakingContents)
{
    startGame();
    Server_Card *lurker = put(players[0], "Test Lurker", ZoneNames::TABLE);
    ASSERT_TRUE(lurker);
    Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
    ASSERT_EQ(hand->getCards().size(), 0); // nothing is drawn at the start of a test game
    recompute();
    EXPECT_TRUE(has(lurker, "Flying"));
    Server_Card *last = nullptr;
    for (const char *name : {"Test Bear", "Test Bear", "Test Sliver", "Test Sliver"}) {
        last = put(players[0], name, ZoneNames::HAND);
        ASSERT_TRUE(last);
    }
    recompute();
    EXPECT_FALSE(has(lurker, "Flying")); // four cards in hand: off
    moveTo(players[0], last, ZoneNames::GRAVE);
    recompute();
    EXPECT_TRUE(has(lurker, "Flying")); // three: on again
    // An opponent's hand size never gates this static (PresentPlayer$ You).
    ASSERT_TRUE(put(players[1], "Test Bear", ZoneNames::HAND));
    recompute();
    EXPECT_TRUE(has(lurker, "Flying"));
}

TEST_F(StaticGateServerTest, GrantedStaticFollowsTheGrantorsGateAndTwoGatesAtOnce)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Granter", ZoneNames::TABLE));
    Server_Card *sliver = put(players[0], "Test Sliver", ZoneNames::TABLE);
    Server_Card *watcher = put(players[0], "Test Watcher", ZoneNames::TABLE);
    ASSERT_TRUE(sliver && watcher);
    recompute();
    EXPECT_EQ(sliver->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1"));
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear);
    recompute();
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3")); // both gates on at once
    EXPECT_EQ(watcher->getPT(), QStringLiteral("3/1"));
    moveTo(players[2], bear, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(sliver->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(watcher->getPT(), QStringLiteral("1/1"));
}

} // namespace
