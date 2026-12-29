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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
const char *kBlade = "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\n";
// Rune of Might's shape: an Aura makes the Equipment it enchants give its wielder +1/+1 and trample.
const char *kRune =
    R"(Name:Test Rune
ManaCost:1 U
Types:Enchantment Aura
S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Equipment | AddStaticAbility$ RuneST
SVar:RuneST:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 1 | AddToughness$ 1 | AddKeyword$ Trample
)";
// "You" in the granted line is the receiver's controller, "Other" is relative to the receiver.
const char *kStandard =
    R"(Name:Test Standard
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ StandardST
SVar:StandardST:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddPower$ 1
)";
// "Self" in the granted line is the receiver.
const char *kHive =
    R"(Name:Test Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ HiveST
SVar:HiveST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 1
)";
// Sedge Sliver's shape: the granted gate reads the receiver's controller's Swamps.
const char *kSwampHive =
    R"(Name:Test Swamp Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ SwampST
SVar:SwampST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 1 | IsPresent$ Swamp.YouCtrl
)";
// The grantor's own gate counts creatures; a type-changing static on the board makes that count undecidable.
const char *kGateHive =
    R"(Name:Test Gate Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | IsPresent$ Creature.YouCtrl | PresentCompare$ GE1 | AddStaticAbility$ GateST
SVar:GateST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 1
)";
const char *kFlyHive =
    R"(Name:Test Fly Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | AddStaticAbility$ FlyST
SVar:FlyST:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Flying
)";
// J2c: the max-speed shape: a gated self grant whose inner line carries `Secondary$ True` (a repeated text line).
const char *kMarkedHive =
    R"(Name:Test Marked Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Creature.Sliver | IsPresent$ Creature.YouCtrl | PresentCompare$ GE1 | AddStaticAbility$ MarkedST & MarkedKW
SVar:MarkedST:Mode$ Continuous | Secondary$ True | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 2
SVar:MarkedKW:Mode$ Continuous | Secondary$ True | AffectedDefined$ Self | AddKeyword$ Deathtouch
)";
// AG1: `Secondary$ True` on the outer line and an AI-hint AddSVar$ beside the grant: both are inert, the grant runs.
const char *kOuterMarkedHive =
    R"(Name:Test Outer Marked Hive
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Secondary$ True | Affected$ Creature.Sliver | AddStaticAbility$ OuterST | AddSVar$ NoSuchHint
SVar:OuterST:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 2 | AddToughness$ 1
)";
const char *kMutator =
    R"(Name:Test Mutator
ManaCost:2
Types:Enchantment
S:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Creature
)";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Sliver", "Test Sliver", "Test Blade", "Test Rune",
                             "Test Standard", "Test Hive", "Test Swamp Hive", "Test Gate Hive", "Test Fly Hive",
                             "Test Marked Hive", "Test Outer Marked Hive", "Test Mutator", "Swamp", "Swamp"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GrantStaticServerTest : public ::testing::Test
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
        server.library.addScript("blade", kBlade);
        server.library.addScript("rune", kRune);
        server.library.addScript("standard", kStandard);
        server.library.addScript("hive", kHive);
        server.library.addScript("swamphive", kSwampHive);
        server.library.addScript("gatehive", kGateHive);
        server.library.addScript("flyhive", kFlyHive);
        server.library.addScript("markedhive", kMarkedHive);
        server.library.addScript("outermarkedhive", kOuterMarkedHive);
        server.library.addScript("mutator", kMutator);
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
        keepAllOpeningHands(game);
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

TEST_F(GrantStaticServerTest, EquippedCreatureGetsTheRunesKeyword)
{
    startGame();
    Server_Card *rune = put(players[0], "Test Rune", ZoneNames::TABLE);
    Server_Card *blade = put(players[0], "Test Blade", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(rune && blade && bear);
    blade->setParentCard(bear);
    EXPECT_FALSE(has(bear, "Trample"));
    rune->setParentCard(blade); // the Aura now enchants the Equipment
    EXPECT_TRUE(has(bear, "Trample"));
    EXPECT_FALSE(has(blade, "Trample"));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    blade->setParentCard(nullptr); // unequipped: the grant has nothing to read
    EXPECT_FALSE(has(bear, "Trample"));
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(GrantStaticServerTest, YouMeansTheReceiversController)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Standard", ZoneNames::TABLE));
    Server_Card *sliverA = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *sliverE = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *bearB = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bearC = put(players[0], "Test Bear", ZoneNames::TABLE); // the grantor's controller: no sliver
    Server_Card *sliverD = put(players[2], "Test Sliver", ZoneNames::TABLE);
    ASSERT_TRUE(sliverA && sliverE && bearB && bearC && sliverD);
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(bearB->getPT(), QStringLiteral("4/2"));   // both of player B's slivers give it +1/+0
    EXPECT_EQ(sliverA->getPT(), QStringLiteral("3/2")); // the other sliver only: "Other" is the receiver's
    EXPECT_EQ(sliverE->getPT(), QStringLiteral("3/2"));
    EXPECT_EQ(bearC->getPT(), QStringLiteral("2/2"));   // read as the grantor's "You" it would be 3/2
    EXPECT_EQ(sliverD->getPT(), QStringLiteral("2/2")); // nothing else of player C's
}

TEST_F(GrantStaticServerTest, SelfMeansTheReceiver)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Hive", ZoneNames::TABLE));
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(sliver && other && bear);
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3")); // once each, not once per sliver
    EXPECT_EQ(other->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2")); // not a Sliver: no grant
}

TEST_F(GrantStaticServerTest, TwoGrantorsBothApply)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Hive", ZoneNames::TABLE));
    ASSERT_TRUE(put(players[1], "Test Hive", ZoneNames::TABLE));
    Server_Card *sliver = put(players[2], "Test Sliver", ZoneNames::TABLE);
    ASSERT_TRUE(sliver);
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("4/4"));
}

TEST_F(GrantStaticServerTest, GrantEndsWhenTheGrantorLeaves)
{
    startGame();
    Server_Card *hive = put(players[0], "Test Hive", ZoneNames::TABLE);
    Server_Card *fly = put(players[0], "Test Fly Hive", ZoneNames::TABLE);
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    ASSERT_TRUE(hive && fly && sliver);
    recompute();
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3"));
    EXPECT_TRUE(has(sliver, "Flying"));
    moveTo(players[0], hive, ZoneNames::GRAVE);
    moveTo(players[0], fly, ZoneNames::GRAVE);
    recompute();
    EXPECT_EQ(sliver->getPT(), QStringLiteral("2/2"));
    EXPECT_FALSE(has(sliver, "Flying"));
}

TEST_F(GrantStaticServerTest, GrantedGateIsReadFromTheReceiversSide)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Swamp Hive", ZoneNames::TABLE));
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    ASSERT_TRUE(sliver);
    ASSERT_TRUE(put(players[0], "Swamp", ZoneNames::TABLE)); // the grantor's controller has a Swamp, the receiver's not
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("2/2"));
    ASSERT_TRUE(put(players[1], "Swamp", ZoneNames::TABLE));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3"));
}

TEST_F(GrantStaticServerTest, UndecidableGateLeavesPtManual)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Gate Hive", ZoneNames::TABLE));
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    ASSERT_TRUE(sliver);
    ASSERT_TRUE(put(players[0], "Test Bear", ZoneNames::TABLE));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3")); // decidable: the grantor's controller has a creature
    // A type-changing static makes "a creature you control" a count the board can't settle: Unknown, never Yes.
    ASSERT_TRUE(put(players[0], "Test Mutator", ZoneNames::TABLE));
    const QSet<const Server_Card *> uncertain = recompute();
    EXPECT_TRUE(uncertain.contains(sliver));
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/3")); // left as it was
}

} // namespace

TEST_F(GrantStaticServerTest, SecondaryMarkedGrantedStaticsRunAndEndWithTheGate)
{
    startGame();
    ASSERT_TRUE(put(players[0], "Test Marked Hive", ZoneNames::TABLE));
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(sliver && bear);
    // The grantor's gate reads its own controller's creatures: none yet, so nothing is granted.
    EXPECT_FALSE(has(sliver, "Deathtouch"));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("2/2"));
    ASSERT_TRUE(put(players[0], "Test Bear", ZoneNames::TABLE));
    EXPECT_TRUE(has(sliver, "Deathtouch"));
    EXPECT_FALSE(has(bear, "Deathtouch"));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("3/4"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}

TEST_F(GrantStaticServerTest, SecondaryMarkedOuterLineRuns)
{
    startGame();
    Server_Card *sliver = put(players[1], "Test Sliver", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(sliver && bear);
    ASSERT_TRUE(put(players[0], "Test Outer Marked Hive", ZoneNames::TABLE));
    EXPECT_TRUE(recompute().isEmpty());
    EXPECT_EQ(sliver->getPT(), QStringLiteral("4/3"));
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
}
