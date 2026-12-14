/** @file set_pt_test.cpp
 *  @brief SET-PT-STATION: a Continuous static that sets base power and toughness (layer 7b) on the cards it affects,
 *         gated by level counters or by `Station$ N` (CR 702.184c: N or more charge counters), with real Forge
 *         scripts. Station also gates the static's AddType$ and AddKeyword$.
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
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is defined in movecard_rng.cpp (grouped test suite).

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
const char *kReal[] = {"a/atmospheric_greenhouse.txt", "a/aettir_and_priwen.txt", "s/student_of_warfare.txt",
                       "b/belt_of_giant_strength.txt", "h/hearthhull_the_worldseed.txt"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Atmospheric Greenhouse", "Aettir and Priwen", "Student of Warfare",
                             "Belt of Giant Strength", "Test Bear", "Test Bear",
                             "Hearthhull, the Worldseed"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SetPtTest : public ::testing::Test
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
        for (const char *file : kReal) {
            const QString script = realScript(file);
            if (script.isEmpty()) {
                GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
            }
            server.library.addScript(file, script.toUtf8().constData());
        }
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

/// Atmospheric Greenhouse: STATION 8+ it is a 5/4 Creature with flying and trample; below 8 it is none of those.
TEST_F(SetPtTest, StationThresholdSetsPtTypeAndKeywords)
{
    startGame();
    Server_Card *ship = put(players[0], "Atmospheric Greenhouse", ZoneNames::TABLE);
    ASSERT_NE(ship, nullptr);
    setCounter(ship, "charge", 7);
    recompute();
    EXPECT_EQ(ship->getPT(), QString());
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, ship).contains("Creature"));
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, ship).keywords.contains("Flying"));

    setCounter(ship, "charge", 8);
    recompute();
    EXPECT_EQ(ship->getPT(), "5/4");
    EXPECT_FALSE(uncertain(ship));
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, ship).contains("Creature"));
    const GrantedKeywords keywords = grantedKeywordsOf(game, server.library, ship);
    EXPECT_TRUE(keywords.keywords.contains("Flying"));
    EXPECT_TRUE(keywords.keywords.contains("Trample"));

    // Losing a charge counter (a cost, an undo) takes it all away again, the P/T included.
    setCounter(ship, "charge", 7);
    recompute();
    EXPECT_EQ(ship->getPT(), QString());
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, ship).contains("Creature"));
}

/// Hearthhull: STATION 2+ grants an activated ability, STATION 8+ a body, keywords and a triggered ability.
TEST_F(SetPtTest, StationThresholdsGrantAbilitiesAndTriggers)
{
    startGame();
    Server_Card *ship = put(players[0], "Hearthhull, the Worldseed", ZoneNames::TABLE);
    ASSERT_NE(ship, nullptr);
    setCounter(ship, "charge", 1);
    recompute();
    EXPECT_TRUE(grantedAbilitiesOf(game, server.library, ship).isEmpty());

    setCounter(ship, "charge", 2);
    recompute();
    EXPECT_EQ(grantedAbilitiesOf(game, server.library, ship).size(), 1);
    EXPECT_TRUE(grantedTriggersOf(game, server.library, ship).lines.isEmpty());
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, ship).contains("Creature"));

    setCounter(ship, "charge", 8);
    recompute();
    EXPECT_EQ(ship->getPT(), "6/7");
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, ship).contains("Creature"));
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, ship).keywords.contains("Haste"));
    EXPECT_EQ(grantedTriggersOf(game, server.library, ship).lines.size(), 1);

    setCounter(ship, "charge", 7);
    recompute();
    EXPECT_EQ(ship->getPT(), QString());
    EXPECT_TRUE(grantedTriggersOf(game, server.library, ship).lines.isEmpty());
}

/// Student of Warfare: LEVEL 2-6 3/3, LEVEL 7+ 4/4, a +1/+1 counter on top (layer 7c after 7b).
TEST_F(SetPtTest, LevelUpSetsBasePt)
{
    startGame();
    Server_Card *student = put(players[0], "Student of Warfare", ZoneNames::TABLE);
    ASSERT_NE(student, nullptr);
    recompute();
    EXPECT_EQ(student->getPT(), "1/1");
    setCounter(student, "level", 2);
    recompute();
    EXPECT_EQ(student->getPT(), "3/3");
    setCounter(student, "level", 7);
    recompute();
    EXPECT_EQ(student->getPT(), "4/4");
    setCounter(student, "P1P1", 1);
    recompute();
    EXPECT_EQ(student->getPT(), "5/5");
    setCounter(student, "level", 0);
    recompute();
    EXPECT_EQ(student->getPT(), "2/2");
}

/// Belt of Giant Strength: equipped creature has base P/T 10/10, and its +1/+1 counter still counts.
TEST_F(SetPtTest, EquipmentSetsBasePtUnderCounters)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *belt = put(players[0], "Belt of Giant Strength", ZoneNames::TABLE);
    ASSERT_TRUE(bear && belt);
    setCounter(bear, "P1P1", 1);
    recompute();
    EXPECT_EQ(bear->getPT(), "3/3");
    belt->setParentCard(bear);
    recompute();
    EXPECT_EQ(bear->getPT(), "11/11");
    belt->setParentCard(nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), "3/3");
}

/// Aettir and Priwen: base P/T X/X where X is its controller's life total, read on every recompute.
TEST_F(SetPtTest, EquipmentSetsBasePtFromLifeTotal)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *aettir = put(players[0], "Aettir and Priwen", ZoneNames::TABLE);
    ASSERT_TRUE(bear && aettir);
    aettir->setParentCard(bear);
    recompute();
    EXPECT_EQ(bear->getPT(), "40/40");
    GameEventStorage ges;
    players[0]->changeLife(-5, ges);
    recompute();
    EXPECT_EQ(bear->getPT(), "35/35");
}

/// Two statics setting the same side to different numbers with the same timestamp stay manual; a later one wins.
TEST_F(SetPtTest, TwoDifferentSetsStayManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    const QList<Server_Card *> deckCards = deck->getCards();
    int beltIdx = -1;
    int aettirIdx = -1;
    for (int i = 0; i < deckCards.size(); ++i) {
        if (deckCards[i]->getName() == QLatin1String("Belt of Giant Strength") && beltIdx < 0) {
            beltIdx = i;
        } else if (deckCards[i]->getName() == QLatin1String("Aettir and Priwen") && aettirIdx < 0) {
            aettirIdx = i;
        }
    }
    ASSERT_TRUE(bear && beltIdx >= 0 && aettirIdx >= 0);
    Server_Card *belt = deckCards[beltIdx];
    Server_Card *aettir = deckCards[aettirIdx];
    CardToMove m1;
    m1.set_card_id(beltIdx);
    CardToMove m2;
    m2.set_card_id(aettirIdx);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, deck, {&m1, &m2}, table, 0, 0), Response::RespOk);
    belt->setParentCard(bear);
    aettir->setParentCard(bear);
    EXPECT_TRUE(uncertain(bear));
}

/// Automation off: nothing is computed, the printed numbers stay.
TEST_F(SetPtTest, AutomationOffSetsNothing)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *belt = put(players[0], "Belt of Giant Strength", ZoneNames::TABLE);
    ASSERT_TRUE(bear && belt);
    belt->setParentCard(bear);
    recompute();
    EXPECT_NE(bear->getPT(), "10/10");
}

} // namespace
