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
#include "game/server_lost_abilities.h"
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
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
                             "Belt of Giant Strength", "Test Bear", "Test Bear", "Hearthhull, the Worldseed"}) {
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

// R5c: layer-7b setters and ability removal, with made-up scripts only (no FORGE_CARDSFOLDER needed).
const char *kSyntheticScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:3 G G\nTypes:Creature Beast\nPT:1/1\nK:Vigilance\n"},
    {"cmc_setter", "Name:Test CMC Setter\nManaCost:2 U\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | Affected$ Creature | SetPower$ AffectedX | SetToughness$ AffectedX\n"
                   "SVar:AffectedX:Count$CardManaCost\n"},
    {"set_five", "Name:Test Set Five\nManaCost:2\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | SetPower$ 5 | SetToughness$ 5\n"},
    {"set_three", "Name:Test Set Three\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature | SetPower$ 3 | SetToughness$ 3\n"},
    {"counter_cda", "Name:Test Counter CDA\nManaCost:2 G\nTypes:Creature\nPT:*/*\n"
                    "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                    "SVar:X:Count$CardCounters.P1P1\n"},
    {"strip_abilities", "Name:Test Strip Abilities\nManaCost:2 U\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"strip_set", "Name:Test Strip Set\nManaCost:2 U\nTypes:Enchantment Aura\n"
                  "S:Mode$ Continuous | AffectedDefined$ Enchanted | RemoveAllAbilities$ True | SetPower$ 1 | "
                  "SetToughness$ 1\n"},
    {"grant_flying", "Name:Test Grant Flying\nManaCost:1 U\nTypes:Enchantment\n"
                     "S:Mode$ Continuous | Affected$ Creature | AddKeyword$ Flying\n"},
    {"pump", "Name:Test Pump\nManaCost:1 G\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature | AddPower$ 2 | AddToughness$ 2\n"},
};

std::string makeSyntheticDeck()
{
    DeckList deck;
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Big", "Test CMC Setter", "Test Set Five", "Test Set Five", "Test Set Three",
                             "Test Set Three", "Test Counter CDA", "Test Strip Abilities", "Test Strip Abilities",
                             "Test Strip Set", "Test Grant Flying", "Test Grant Flying", "Test Pump", "Test Pump"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The same server fixture, loading only made-up scripts, so the layer-7b cases run without a Forge checkout.
class SetPtSyntheticTest : public ::testing::Test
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
        for (const auto &[path, text] : kSyntheticScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame()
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
            cmd.set_deck(makeSyntheticDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    static void moveToGrave(Server_Player *player, Server_Card *card)
    {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    bool uncertain(const Server_Card *card)
    {
        GameEventStorage ges;
        QSet<const Server_Card *> unsure;
        recomputePtStatics(game, server.library, ges, &unsure);
        return unsure.contains(card);
    }
};

/// Opalescence / March of the Machines: `SetPower$ AffectedX` reads the affected card's own value, in layer 7b, and
/// counters still add on top in layer 7c.
TEST_F(SetPtSyntheticTest, SetStaticReadsAffectedCount)
{
    startGame();
    Server_Card *big = put(players[0], "Test Big");
    Server_Card *setter = put(players[0], "Test CMC Setter");
    ASSERT_TRUE(big && setter);
    recompute();
    EXPECT_EQ(big->getPT(), QString("5/5")) << "mana value 5";
    EXPECT_FALSE(uncertain(big));
    ASSERT_TRUE(big->setCounterByType(QStringLiteral("+1/+1"), 2));
    recompute();
    EXPECT_EQ(big->getPT(), QString("7/7")) << "the set applies first, then the counters";
}

/// Two layer-7b setters: the newest timestamp wins, and removing it falls back to the older one.
TEST_F(SetPtSyntheticTest, NewerSetStaticWinsAndLeavingFallsBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *five = put(players[0], "Test Set Five");
    ASSERT_TRUE(bear && five);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("5/5"));
    Server_Card *three = put(players[0], "Test Set Three");
    ASSERT_NE(three, nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("3/3")) << "the newer setter wins";
    moveToGrave(players[0], three);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("5/5")) << "the older setter applies again";
}

/// A setter and an additive static: layer 7b runs before 7c, whatever the timestamps.
TEST_F(SetPtSyntheticTest, SetRunsBeforeAdditiveRegardlessOfTimestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *pump = put(players[0], "Test Pump");
    ASSERT_TRUE(bear && pump);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("4/4"));
    Server_Card *five = put(players[0], "Test Set Five");
    ASSERT_NE(five, nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("7/7")) << "the set applies in 7b, the earlier pump still adds in 7c";
    Server_Card *pump2 = put(players[0], "Test Pump");
    ASSERT_NE(pump2, nullptr);
    recompute();
    EXPECT_EQ(bear->getPT(), QString("9/9")) << "both pumps add after the set";
}

/// CR 208.5: a `*/*` characteristic-defining P/T ability stripped by a layer-6 removal counts as 0, and the
/// remaining P/T changes (counters, layer 7c) still apply.
TEST_F(SetPtSyntheticTest, StrippedCdaCountsAsZeroAndCountersStillApply)
{
    startGame();
    Server_Card *cda = put(players[0], "Test Counter CDA");
    ASSERT_TRUE(cda);
    ASSERT_TRUE(cda->setCounterByType(QStringLiteral("+1/+1"), 2));
    recompute();
    EXPECT_EQ(cda->getPT(), QString("4/4")) << "2 from the CDA, 2 from the counters in layer 7c";
    EXPECT_EQ(abilityLossOf(game, server.library, cda).kind, AbilityLossKind::None);
    Server_Card *strip = put(players[1], "Test Strip Abilities");
    ASSERT_NE(strip, nullptr);
    recompute();
    EXPECT_EQ(abilityLossOf(game, server.library, cda).kind, AbilityLossKind::Lost);
    EXPECT_EQ(cda->getCounters().size(), 1) << "the counters are still on the card";
    EXPECT_FALSE(uncertain(cda));
    EXPECT_EQ(cda->getPT(), QString("2/2")) << "stripped * is 0, then the two +1/+1 counters";
}

/// A removal line that also sets base P/T: the stripped CDA is 0, the line sets 1/1 in layer 7b, counters add after.
TEST_F(SetPtSyntheticTest, RemovalLineSetsPtAfterStrippedCda)
{
    startGame();
    Server_Card *cda = put(players[0], "Test Counter CDA");
    Server_Card *aura = put(players[0], "Test Strip Set");
    ASSERT_TRUE(cda && aura);
    ASSERT_TRUE(cda->setCounterByType(QStringLiteral("+1/+1"), 2));
    aura->setParentCard(cda);
    recompute();
    EXPECT_EQ(abilityLossOf(game, server.library, cda).kind, AbilityLossKind::Lost);
    EXPECT_EQ(cda->getPT(), QString("3/3")) << "base 0/0, set 1/1, then two counters";
}

/// A characteristic-defining Set P/T reads AffectedX for both sides, not only power.
TEST(SetPtAmount, CdaReadsAffectedCountForPowerAndToughness)
{
    const rules::ScriptAbility ability = rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | CharacteristicDefining$ True | SetPower$ AffectedX | "
                       "SetToughness$ AffectedX"));
    const QMap<QString, QString> svars{{QStringLiteral("AffectedX"), QStringLiteral("Count$CardManaCost")}};
    const rules::PtStatic cda = rules::PtStatic::parse(ability, svars);
    EXPECT_EQ(cda.kind, rules::PtStatic::Cda);
    EXPECT_TRUE(cda.power.perAffected);
    EXPECT_TRUE(cda.toughness.perAffected);
}

/// A Command-zone line that also changes types (Karn's vanguard) is read: #2435 made the type-grant walk read
/// command-zone hosts beside the P/T reader. A host zone neither reader walks (the hand) still stays manual.
TEST(SetPtAmount, CommandZoneTypeLineStaysManual)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(
        "Name:Test Command Setter\nManaCost:2\nTypes:Vanguard\n"
        "S:Mode$ Continuous | EffectZone$ Command | Affected$ Artifact.nonCreature+YouCtrl | SetPower$ AffectedX | "
        "SetToughness$ AffectedX | AddType$ Creature\n"
        "SVar:AffectedX:Count$CardManaCost\n"));
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    EXPECT_FALSE(support.vetoReasons.contains(QStringLiteral("static-param:Continuous.AddType")))
        << support.vetoReasons.join(',').toStdString();
    const rules::CardScript hand = rules::CardScript::parse(QString::fromUtf8(
        "Name:Test Hand Setter\nManaCost:2\nTypes:Creature\nPT:1/1\n"
        "S:Mode$ Continuous | EffectZone$ Hand | Affected$ Artifact.nonCreature+YouCtrl | AddType$ Creature\n"));
    const rules::FaceSupport handSupport = rules::checkSupport(hand.faces[0]);
    EXPECT_TRUE(handSupport.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << handSupport.vetoReasons.join(',').toStdString();
}

/// RemoveAllAbilities by timestamp: a grant that entered before the removal is gone, one after it survives.
TEST_F(SetPtSyntheticTest, RemoveAllAbilitiesOrdersGrantedKeywordsByTimestamp)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *first = put(players[0], "Test Grant Flying");
    ASSERT_TRUE(bear && first);
    recompute();
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Flying"));
    Server_Card *strip = put(players[0], "Test Strip Abilities");
    ASSERT_NE(strip, nullptr);
    recompute();
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Flying"))
        << "an older grant is removed";
    Server_Card *later = put(players[0], "Test Grant Flying");
    ASSERT_NE(later, nullptr);
    recompute();
    EXPECT_TRUE(grantedKeywordsOf(game, server.library, bear).keywords.contains("Flying"))
        << "a newer grant survives the removal";
}

} // namespace
