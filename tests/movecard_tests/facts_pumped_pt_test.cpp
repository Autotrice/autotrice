/** @file facts_pumped_pt_test.cpp
 *  @brief Tests for FACTS-PUMPED-PT: serverrules::factsOf reads a creature's current power and toughness (until-end-of-
 *         turn pumps, +1/+1 and -1/-1 counters, until-end-of-turn set P/T) when the card has no computed P/T string,
 *         without counting them twice when it has one. The cards are made up.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    // The Dire Tactics form: exile, then lose life equal to the target's toughness / power.
    {"tactics", "Name:Test Tactics\nManaCost:W B\nTypes:Instant\n"
                "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                "SubAbility$ DBLose\n"
                "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ X\nSVar:X:Targeted$CardToughness\n"},
    {"smash", "Name:Test Smash\nManaCost:R\nTypes:Instant\n"
              "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
              "SubAbility$ DBLose\n"
              "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ X\nSVar:X:Targeted$CardPower\n"},
    {"growth", "Name:Test Growth\nManaCost:G\nTypes:Instant\n"
               "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +3\n"},
    {"shrivel", "Name:Test Shrivel\nManaCost:B\nTypes:Instant\n"
                "A:SP$ Pump | ValidTgts$ Creature | NumAtt$ -1 | NumDef$ -1 | IsCurse$ True\n"},
    {"mark", "Name:Test Mark\nManaCost:W\nTypes:Instant\n"
             "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature | AddPower$ 1 | AddToughness$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tactics", "Test Smash", "Test Growth", "Test Shrivel", "Test Mark", "Test Banner"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        for (const char *name : {"Test Bear", "Test Forest"}) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class FactsPumpedPtTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }


    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }


    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }


    /// Casts @p spell (from player @p caster's library) at @p target and resolves it.
    Server_Card *cast(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *card = put(caster, spell, ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, card, target), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(caster, card, ges), Response::RespOk);
        return card;
    }

    rules::CardFacts facts(const Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, true);
    }

    rules::Match matches(const QString &selector, const Server_Card *card)
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(selector);
        EXPECT_TRUE(parsed.isSupported()) << selector.toStdString();
        return parsed.matches(facts(card));
    }

    void expectPT(const Server_Card *card, int power, int toughness)
    {
        const rules::CardFacts f = facts(card);
        EXPECT_TRUE(f.powerKnown);
        EXPECT_EQ(f.power, power);
        EXPECT_EQ(f.toughness, toughness);
    }

    /// Adds an until-end-of-turn buff to @p card as a Pump/Animate would.
    void buff(const Server_Card *card, int power, int toughness)
    {
        EndOfTurnBuff b;
        b.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        b.targetCardId = card->getId();
        b.addPower = power;
        b.addToughness = toughness;
        game->addEotBuffs({b});
    }

    /// Runs the server's P/T recompute, which writes the computed P/T string on every battlefield card.
    void recompute()
    {
        GameEventStorage ges;
        recomputePtStatics(game, server.library, ges);
    }

    void endOfTurn()
    {
        const QList<EndOfTurnBuff> all = game->getEotBuffs();
        game->removeEotBuffs(all);
    }
};

TEST_F(FactsPumpedPtTest, APumpedCreatureReadsItsPumpedPowerAndToughness)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, 3);
    expectPT(bear, 3, 5);
    EXPECT_EQ(matches("Creature.powerGE3", bear), rules::Match::Yes);
    EXPECT_EQ(matches("Creature.toughnessGE5", bear), rules::Match::Yes);
    EXPECT_EQ(matches("Creature.toughnessGE6", bear), rules::Match::No);
}

TEST_F(FactsPumpedPtTest, ANegativePumpLowersThem)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    buff(bear, -1, -1);
    expectPT(bear, 1, 1);
    EXPECT_EQ(matches("Creature.powerLE1", bear), rules::Match::Yes);
}

TEST_F(FactsPumpedPtTest, ACounterAndAPumpAreBothCountedOnce)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast(players[1], "Test Mark", bear);
    expectPT(bear, 3, 3);
    buff(bear, 1, 3);
    expectPT(bear, 4, 6);
}

TEST_F(FactsPumpedPtTest, AStaticInPlayIsNotCountedTwice)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Banner", ZoneNames::TABLE);
    cast(players[1], "Test Growth", bear);
    recompute(); // the computed string now reads 3/3 from the banner plus the pump: 4/6
    EXPECT_EQ(bear->getPT(), "4/6");
    expectPT(bear, 4, 6);
}

TEST_F(FactsPumpedPtTest, ACounterWithAComputedStringIsNotCountedTwice)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast(players[1], "Test Mark", bear);
    buff(bear, 1, 3);
    recompute();
    EXPECT_EQ(bear->getPT(), "4/6");
    expectPT(bear, 4, 6);
}

TEST_F(FactsPumpedPtTest, AfterTheTurnEndsAComputedStringIsRecomputedToTheBaseValue)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, 3);
    recompute();
    expectPT(bear, 3, 5);
    endOfTurn();
    recompute();
    expectPT(bear, 2, 2);
}

TEST_F(FactsPumpedPtTest, AnUntilEndOfTurnSetPtIsReadAndThePumpComesAfterIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EndOfTurnBuff set;
    set.targetPlayerId = players[1]->getPlayerId();
    set.targetCardId = bear->getId();
    set.setsPT = true;
    set.setPower = 5;
    set.setToughness = 4;
    game->addEotBuffs({set});
    expectPT(bear, 5, 4);
    buff(bear, 1, 1);
    expectPT(bear, 6, 5);
}

TEST_F(FactsPumpedPtTest, AfterTheTurnEndsTheBaseValueIsBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    buff(bear, 1, 3);
    expectPT(bear, 3, 5);
    endOfTurn();
    expectPT(bear, 2, 2);
}

TEST_F(FactsPumpedPtTest, ALifeLossEqualToAPumpedToughnessCountsThePump)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast(players[1], "Test Growth", bear);
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(life(players[0]), before - 5);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(FactsPumpedPtTest, ALifeLossEqualToAPumpedPowerCountsThePump)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast(players[1], "Test Growth", bear);
    Server_Card *spell = put(players[0], "Test Smash", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), before - 3);
}

TEST_F(FactsPumpedPtTest, ALifeLossAfterANegativePumpCountsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    cast(players[1], "Test Shrivel", bear);
    Server_Card *spell = put(players[0], "Test Tactics", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), before - 1);
}

} // namespace
