/** @file affected_x_test.cpp
 *  @brief `AddPower$ AffectedX`: a Continuous static's amount counted once per affected card (its counters, colours,
 *         and "You" / "Other" taken from that card), plus the shapes that must stay manual.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/pt_static.h>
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
const char *kCounterLord =
    "Name:Test Counter Lord\nManaCost:4 G\nTypes:Creature Human\nPT:3/3\n"
    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX | AddToughness$ AffectedX\n"
    "SVar:AffectedX:Count$CardCounters.P1P1\n";
const char *kColorLord = "Name:Test Color Lord\nManaCost:2\nTypes:Artifact\n"
                         "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX\n"
                         "SVar:AffectedX:Count$CardNumColors\n";
const char *kPodium = "Name:Test Podium\nManaCost:3\nTypes:Artifact\n"
                      "S:Mode$ Continuous | Affected$ Creature.Legendary+YouCtrl | AddPower$ AffectedX | "
                      "AddToughness$ AffectedX\nSVar:AffectedX:Count$Valid Creature.Legendary+Other+YouCtrl\n";
const char *kLegend = "Name:Test Legend\nManaCost:1 G\nTypes:Legendary Creature Bear\nPT:2/2\n";
const char *kChromaLord =
    "Name:Test Chroma Lord\nManaCost:3 W\nTypes:Enchantment\n"
    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX | AddToughness$ AffectedX\n"
    "SVar:AffectedX:Count$ChromaSource.White\n";
const char *kWhiteHybrid = "Name:Test Hybrid\nManaCost:W W/U\nTypes:Creature Knight\nPT:1/1\n";
const char *kToxrill = "Name:Test Toxrill\nManaCost:5 B B\nTypes:Legendary Creature Slug\nPT:7/7\n"
                       "S:Mode$ Continuous | Affected$ Creature.YouDontCtrl | AddPower$ -AffectedX | "
                       "AddToughness$ -AffectedX\nSVar:AffectedX:Count$CardCounters.SLIME\n";
const char *kGlobalYou = "Name:Test Global You\nManaCost:2 W\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Creature | AddPower$ AffectedX\n"
                         "SVar:AffectedX:Count$Valid Creature.Other+YouCtrl\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Counter Lord", "Test Color Lord", "Test Podium", "Test Legend", "Test Legend", "Test Chroma Lord",
          "Test Hybrid", "Test Toxrill", "Test Global You", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AffectedXTest : public ::testing::Test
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
        server.library.addScript("lord", kCounterLord);
        server.library.addScript("color", kColorLord);
        server.library.addScript("podium", kPodium);
        server.library.addScript("legend", kLegend);
        server.library.addScript("chroma", kChromaLord);
        server.library.addScript("hybrid", kWhiteHybrid);
        server.library.addScript("toxrill", kToxrill);
        server.library.addScript("globalyou", kGlobalYou);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool automate = true)
    {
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
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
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

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    static void setCounter(Server_Card *card, const char *type, int value)
    {
        (void)card->setCounterByType(QString::fromLatin1(type), value);
    }

    bool uncertain(const Server_Card *card)
    {
        GameEventStorage ges;
        QSet<const Server_Card *> unsure;
        recomputePtStatics(game, server.library, ges, &unsure);
        return unsure.contains(card);
    }
};

/// Clamavus shape: +1/+1 per +1/+1 counter on the affected card itself, for each creature its controller has.
TEST_F(AffectedXTest, CountersOnEachAffectedCard)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Counter Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(lord && bear && theirs);
    recompute();
    EXPECT_EQ(lord->getPT(), "3/3");
    EXPECT_EQ(bear->getPT(), "2/2");
    setCounter(bear, "P1P1", 2);
    setCounter(theirs, "P1P1", 2);
    recompute();
    EXPECT_EQ(bear->getPT(), "6/6");   // 2/2 base, two counters, two more from the lord
    EXPECT_EQ(theirs->getPT(), "4/4"); // not its controller's lord: the counters alone
    EXPECT_EQ(lord->getPT(), "3/3");
    EXPECT_FALSE(uncertain(bear));
}

/// Civic Saber shape: +1 per colour of the affected card, not of the source.
TEST_F(AffectedXTest, ColoursOfEachAffectedCard)
{
    startGame();
    Server_Card *saber = put(players[0], "Test Color Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(saber && bear);
    recompute();
    EXPECT_EQ(bear->getPT(), "3/2"); // a green bear; the colourless artifact source would add nothing
    EXPECT_FALSE(uncertain(bear));
}

/// Heroes' Podium shape: "Other" and "You" are read from each affected card.
TEST_F(AffectedXTest, ValidCountsSeenFromEachAffectedCard)
{
    startGame();
    Server_Card *podium = put(players[0], "Test Podium", ZoneNames::TABLE);
    Server_Card *a = put(players[0], "Test Legend", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Legend", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Legend", ZoneNames::TABLE);
    ASSERT_TRUE(podium && a && b && theirs);
    recompute();
    EXPECT_EQ(a->getPT(), "3/3"); // the other legend you control
    EXPECT_EQ(b->getPT(), "3/3");
    EXPECT_EQ(theirs->getPT(), "2/2");
    EXPECT_FALSE(uncertain(a));
}

TEST_F(AffectedXTest, ChromaSourceCountsWhiteManaSymbolsPerCreature)
{
    startGame();
    Server_Card *chroma = put(players[0], "Test Chroma Lord", ZoneNames::TABLE);
    Server_Card *hybrid = put(players[0], "Test Hybrid", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(chroma && hybrid && bear);
    recompute();
    EXPECT_EQ(hybrid->getPT(), "3/3"); // {W} and {W/U} both count as white
    EXPECT_EQ(bear->getPT(), "2/2");   // {1}{G}: zero white symbols
    EXPECT_FALSE(uncertain(hybrid));
}

TEST_F(AffectedXTest, NegatedAffectedXAndGlobalYouCtrlController)
{
    startGame();
    Server_Card *toxrill = put(players[0], "Test Toxrill", ZoneNames::TABLE);
    Server_Card *globalYou = put(players[0], "Test Global You", ZoneNames::TABLE);
    Server_Card *ownBear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(toxrill && globalYou && ownBear && oppBear);
    setCounter(oppBear, "SLIME", 1);
    recompute();
    // P0 controls toxrill and ownBear (2 P0 creatures): globalYou counts P0 creatures ("YouCtrl" = P0).
    // ownBear gets +1 from toxrill (Other+YouCtrl = 1); oppBear gets +2 from globalYou and -1/-1 from SLIME = 3/1.
    EXPECT_EQ(ownBear->getPT(), "3/2");
    EXPECT_EQ(oppBear->getPT(), "3/1");
    EXPECT_FALSE(uncertain(oppBear));
}

TEST_F(AffectedXTest, AutomationOffAddsNothing)
{
    startGame(false);
    Server_Card *lord = put(players[0], "Test Counter Lord", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(lord && bear);
    setCounter(bear, "P1P1", 2);
    recompute();
    EXPECT_NE(bear->getPT(), "6/6");
}

TEST(AffectedXParse, SupportedShapesArePerAffected)
{
    using namespace rules;
    const auto parse = [](const char *svar) {
        return PtStatic::parse(
            ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX | "
                                                "AddToughness$ AffectedX")),
            {{"AffectedX", QString::fromLatin1(svar)}});
    };
    for (const char *svar : {"Count$CardCounters.P1P1", "Count$CardNumColors", "Count$ChromaSource.White",
                             "Count$Valid Creature.Legendary+Other+YouCtrl", "Count$Valid Creature.YouCtrl/Times.2",
                             "Count$Valid Creature.sharesCreatureTypeWith+Other",
                             "Count$ValidSelf Card$CreatureType/LimitMax.10", "Count$CardNumAttacksThisTurn",
                             "Count$TotalValue Bushido"}) {
        const PtStatic s = parse(svar);
        EXPECT_EQ(s.kind, PtStatic::Additive) << svar;
        EXPECT_TRUE(s.power.perAffected) << svar;
        EXPECT_TRUE(s.toughness.perAffected) << svar;
    }
}

TEST(AffectedXParse, UnsupportedShapesStayManual)
{
    using namespace rules;
    const char *line = "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ AffectedX";
    for (const char *svar : {"Count$Valid Card.AttachedBy", "ChosenCard$TotalValue Toxic"}) {
        const PtStatic s = PtStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)),
                                           {{"AffectedX", QString::fromLatin1(svar)}});
        EXPECT_EQ(s.kind, PtStatic::Unsupported) << svar;
    }
    // A per-affected amount whose inner count can't be read stays manual.
    const PtStatic set = PtStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature | SetPower$ AffectedX")),
        {{"AffectedX", "Count$ChosenCard$TotalValue Toxic"}});
    EXPECT_EQ(set.kind, PtStatic::Unsupported);
}

} // namespace
