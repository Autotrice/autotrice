/** @file t5_repl_mana_test.cpp
 *  @brief MANA-PRODUCE-REPLACE: a `ProduceMana` line whose `ReplaceMana` body the server reads changes the mana a mana
 *         ability makes (type, colour, amount, only-filter) instead of refusing the tap; a body it can't read (a
 *         colour choice) still refuses it. Made-up cards, 3 players.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"mountain", "Name:Mountain\nTypes:Basic Land Mountain\n"},
    {"twin", "Name:Test Twin\nTypes:Artifact Land\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"prism", "Name:Test Prism\nTypes:Artifact Land\nA:AB$ Mana | Cost$ T | Produced$ Combo G W | Amount$ 2\n"},
    {"taint", "Name:Test Taint\nTypes:Enchantment\n"
              "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ DBB\n"
              "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
    {"whiten", "Name:Test Whiten\nTypes:Enchantment\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ DWW\n"
               "SVar:DWW:DB$ ReplaceMana | ReplaceType$ W\n"},
    {"doubler", "Name:Test Doubler\nTypes:Enchantment\n"
                "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | ValidCard$ Permanent | "
                "ReplaceWith$ Twice\nSVar:Twice:DB$ ReplaceMana | ReplaceAmount$ 2\n"},
    {"tripler", "Name:Test Tripler\nTypes:Enchantment\n"
                "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | ValidCard$ Permanent | "
                "ReplaceWith$ Thrice\nSVar:Thrice:DB$ ReplaceMana | ReplaceAmount$ 3\n"},
    {"quarum", "Name:Test Quarum\nTypes:Artifact\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ QuarumProduce\n"
               "SVar:QuarumProduce:DB$ ReplaceMana | ReplaceColor$ C | ReplaceOnly$ W\n"},
    {"sphere", "Name:Test Sphere\nTypes:Artifact\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ManaAmount$ GE2 | "
               "ReplaceWith$ ProduceC\nSVar:ProduceC:DB$ ReplaceMana | ReplaceMana$ C\n"},
    {"garden", "Name:Test Garden\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G W\n"},
    {"vault", "Name:Test Vault\nTypes:Land\n"
              "A:AB$ Mana | Cost$ T SubCounter<X/STORAGE> | Produced$ C | Amount$ X\nSVar:X:Count$xPaid\n"},
    {"vista", "Name:Test Vista\nTypes:Land\n"
              "A:AB$ Mana | Cost$ T | Produced$ Special EachColorAmong_Valid Permanent.YouCtrl\n"},
    {"trio", "Name:Test Trio\nManaCost:W U B\nTypes:Enchantment\n"},
    {"blight", "Name:Test Blight\nTypes:Enchantment\n"
               "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ ProduceB\n"
               "SVar:ProduceB:DB$ ReplaceMana | ReplaceMana$ B\n"},
    {"choicebody", "Name:Test Choice Body\nTypes:Enchantment\n"
                   "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ ProduceAny\n"
                   "SVar:ProduceAny:DB$ ReplaceMana | ReplaceType$ Any\n"},
    {"spellonly", "Name:Test Spell Only\nTypes:Enchantment\n"
                  "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidSA$ Spell | ReplaceWith$ DBB\n"
                  "SVar:DBB:DB$ ReplaceMana | ReplaceType$ B\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Taint", "Test Whiten", "Test Doubler", "Test Tripler", "Test Quarum", "Test Sphere",
                             "Test Choice Body", "Test Spell Only", "Test Twin", "Test Garden", "Test Blight",
                             "Test Prism", "Test Vault", "Test Vista", "Test Trio"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Plains", "main");
        deck.addCard("Mountain", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplManaTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += qMax(0, pool(player, QString::fromLatin1(name)));
        }
        return n;
    }

    static Response::ResponseCode
    tap(Server_Player *player, const Server_Card *card, int ability = 0, const QStringList &choice = {})
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        cmd.set_ability_index(ability);
        for (const QString &entry : choice) {
            cmd.add_choice(entry.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdTapForMana(cmd, rc, ges);
    }
};

TEST_F(ReplManaTest, TypeReplacementChangesTheMana)
{
    startGame();
    put(players[1], "Test Taint"); // "if a land is tapped for mana, it produces B instead"
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(tap(players[0], forest), Response::RespOk);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(ReplManaTest, AmountReplacementsMultiply)
{
    startGame();
    put(players[0], "Test Doubler"); // ValidActivator$ You: its controller taps
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(tap(players[0], forest), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2);

    put(players[0], "Test Tripler");
    Server_Card *second = put(players[0], "Forest");
    ASSERT_NE(second, nullptr);
    EXPECT_EQ(tap(players[0], second), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 2 + 6) << "the two multipliers apply one after the other";
}

TEST_F(ReplManaTest, OnlyFilterLeavesOtherColoursAlone)
{
    startGame();
    put(players[1], "Test Quarum"); // only W becomes C
    Server_Card *plains = put(players[0], "Plains");
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(plains, nullptr);
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(tap(players[0], plains), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(tap(players[0], forest), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ReplManaTest, AmountFilterSeparatesOneManaFromTwo)
{
    startGame();
    put(players[1], "Test Sphere"); // if a land is tapped for 2+, it produces C
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(tap(players[0], forest), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);

    Server_Card *twin = put(players[0], "Test Twin");
    ASSERT_NE(twin, nullptr);
    EXPECT_EQ(tap(players[0], twin), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1) << "{C} instead of any other type and amount";
    EXPECT_EQ(pool(players[0], "g"), 1);

    EXPECT_EQ(tap(players[0], put(players[0], "Test Garden")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2) << "one more for a land that makes two colours";
    EXPECT_EQ(totalPool(players[0]), 3);
}

TEST_F(ReplManaTest, AFixedTypeAndAmountMakesOneManaOfEveryLand)
{
    startGame();
    put(players[1], "Test Blight"); // "it produces {B} instead of any other type and amount"
    int expected = 0;
    for (const char *name : {"Forest", "Test Twin", "Test Garden"}) {
        EXPECT_EQ(tap(players[0], put(players[0], name)), Response::RespOk) << name;
        EXPECT_EQ(pool(players[0], "b"), ++expected) << name;
        EXPECT_EQ(totalPool(players[0]), expected) << name;
    }
}

TEST_F(ReplManaTest, ATypeAloneKeepsTheAmount)
{
    startGame();
    put(players[1], "Test Taint"); // "it produces {B} instead of any other type"
    EXPECT_EQ(tap(players[0], put(players[0], "Test Twin")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 2);
    EXPECT_EQ(totalPool(players[0]), 2);
}

// The player tapping orders the replacements (CR 616.1): one {C} first and then twice as much is the better order.
TEST_F(ReplManaTest, OneManaIsDoubledAfterwards)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[0], "Test Doubler");
    EXPECT_EQ(tap(players[0], put(players[0], "Test Twin")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_EQ(totalPool(players[0]), 2);
}

// Here only one order is possible: the sphere says nothing about one mana until it has been doubled (CR 616.1f).
TEST_F(ReplManaTest, DoublingBringsALandUnderTheAmountFilter)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[0], "Test Doubler");
    EXPECT_EQ(tap(players[0], put(players[0], "Forest")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
}

// The best order puts the sphere between the multipliers: two mana, then one {C}, then three (CR 616.1). Each applies
// once.
TEST_F(ReplManaTest, OneManaFallsBetweenTwoMultipliers)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[0], "Test Doubler");
    put(players[0], "Test Tripler");
    EXPECT_EQ(tap(players[0], put(players[0], "Forest")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 3) << "doubled, one {C}, tripled";
    EXPECT_EQ(totalPool(players[0]), 3);

    EXPECT_EQ(tap(players[0], put(players[0], "Test Twin")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 3 + 6) << "a two-mana land: one {C} first, then both multipliers";
    EXPECT_EQ(totalPool(players[0]), 9);
}

// The second sphere applies as soon as the one {C} is doubled, so it can't be put before the doubler.
TEST_F(ReplManaTest, TwoLinesAboutTheAmountEachApply)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[0], "Test Sphere");
    put(players[0], "Test Doubler");
    EXPECT_EQ(tap(players[0], put(players[0], "Test Twin")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
}

// How much a storage land makes is known only when it is tapped: one mana for each counter removed.
TEST_F(ReplManaTest, AStorageLandIsJudgedByTheManaItMakes)
{
    startGame();
    Server_Card *vault = put(players[0], "Test Vault");
    ASSERT_NE(vault, nullptr);
    put(players[1], "Test Sphere");
    const auto tapFor = [&](int counters) {
        vault->setTapped(false);
        EXPECT_TRUE(vault->setCounterByType(QStringLiteral("STORAGE"), counters, nullptr));
        const int before = totalPool(players[0]);
        EXPECT_EQ(tap(players[0], vault, 0, {QString::number(counters)}), Response::RespOk) << counters;
        EXPECT_EQ(vault->getCounters().value(vault->counterIdForType(QStringLiteral("STORAGE")), 0), 0);
        return totalPool(players[0]) - before;
    };
    EXPECT_EQ(tapFor(1), 1);
    EXPECT_EQ(tapFor(3), 1) << "one {C} instead of {C}{C}{C}";
    put(players[0], "Test Doubler");
    EXPECT_EQ(tapFor(3), 2) << "one {C} first, then doubled";
    EXPECT_EQ(tapFor(1), 1) << "doubled first, then one {C}";
}

TEST_F(ReplManaTest, ALandThatMakesOneOfEachColourIsJudgedByTheManaItMakes)
{
    startGame();
    put(players[0], "Test Trio"); // white, blue and black
    Server_Card *vista = put(players[0], "Test Vista");
    ASSERT_NE(vista, nullptr);
    EXPECT_EQ(tap(players[0], vista), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 3);
    vista->setTapped(false);
    put(players[1], "Test Sphere");
    EXPECT_EQ(tap(players[0], vista), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    EXPECT_EQ(totalPool(players[0]), 4);
}

// Without a multiplier every order ends in one {B}: the blight applies whatever the sphere did.
TEST_F(ReplManaTest, TwoTypesThatEndTheSameInEveryOrderAreNotRefused)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[1], "Test Blight");
    EXPECT_EQ(tap(players[0], put(players[0], "Test Twin")), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(totalPool(players[0]), 1);
}

// {B} doubled is two mana again, so the sphere applies in one order and not in the other: the player's choice.
TEST_F(ReplManaTest, ATypeThatDependsOnTheOrderIsRefused)
{
    startGame();
    put(players[1], "Test Sphere");
    put(players[1], "Test Blight");
    put(players[0], "Test Doubler");
    Server_Card *forest = put(players[0], "Forest");
    EXPECT_NE(tap(players[0], forest), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

TEST_F(ReplManaTest, UndoTakesTheOneManaBack)
{
    startGame();
    put(players[1], "Test Sphere");
    Server_Card *twin = put(players[0], "Test Twin");
    ASSERT_EQ(tap(players[0], twin), Response::RespOk);
    ASSERT_EQ(totalPool(players[0]), 1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdUndoMana(Command_UndoMana(), rc, ges), Response::RespOk);
    EXPECT_FALSE(twin->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

// Payment planning counts what the tap makes; a land with a colour choice that makes less is left to the player.
TEST_F(ReplManaTest, ThePlannerDoesNotCountOnManaTheLandNoLongerMakes)
{
    startGame();
    const Server_Card *forest = put(players[0], "Forest");
    const Server_Card *twin = put(players[0], "Test Twin");
    const Server_Card *prism = put(players[0], "Test Prism");
    ASSERT_NE(prism, nullptr);
    const auto planned = [this](const Server_Card *card) {
        for (const ManaSource &source : ManaTapper(game, players[0], server.library).sources()) {
            if (source.cardId == card->getId()) {
                return source.amount;
            }
        }
        return 0;
    };
    ASSERT_EQ(planned(twin), 2);
    ASSERT_EQ(planned(prism), 2);
    put(players[1], "Test Sphere");
    EXPECT_EQ(planned(twin), 1);
    EXPECT_EQ(planned(prism), 0);
    EXPECT_EQ(planned(forest), 1);
}

TEST_F(ReplManaTest, SpellOnlyLineDoesNotHoldAManaAbility)
{
    startGame();
    put(players[1], "Test Spell Only");
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(tap(players[0], forest), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
}

TEST_F(ReplManaTest, SeveralDifferentTypeReplacementsRefuse)
{
    startGame();
    put(players[1], "Test Taint");  // every land makes B
    put(players[1], "Test Whiten"); // every land makes W
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_NE(tap(players[0], forest), Response::RespOk);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

} // namespace
