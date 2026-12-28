/** @file train_t8_542_infect_and_wither_combat_damage_to_creatures_test.cpp
 *  @brief T8-542: combat damage from a creature with Infect or Wither to another creature is dealt as
 *         -1/-1 counters instead of marked damage (CR 120.3d), through the counter replacements; deathtouch
 *         still makes it lethal, lifelink still gains the life, and one undo takes the counters back.
 *         Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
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

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    {"big", "Name:Test Big\nManaCost:4 G\nTypes:Creature Beast\nPT:5/5\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nK:Infect\n"},
    {"stinger", "Name:Test Stinger\nManaCost:B\nTypes:Creature Scorpion\nPT:1/1\nK:Infect\nK:Deathtouch\n"},
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:2/2\nK:Infect\nK:Lifelink\n"},
    {"ram", "Name:Test Ram Gang\nManaCost:1 R\nTypes:Creature Goblin Warrior\nPT:3/3\nK:Wither\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
                "ValidCounterType$ M1M1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ M1M1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Ogre", "Test Big", "Test Golem", "Test Elf", "Test Stinger",
                             "Test Leech", "Test Ram Gang", "Test Doubler"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8_542Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to, with the P/T the test needs (the server
    /// only knows P/T from the client's card database).
    static Server_Card *put(Server_Player *player, const QString &name, const QString &pt = QString())
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, ZoneNames::TABLE)->getCards()) {
                        if (!before.contains(moved)) {
                            if (!pt.isEmpty()) {
                                moved->setPT(pt);
                            }
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int countersOf(const Server_Card *card, const char *kind)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
    }

    static int poisonOf(Server_Player *player)
    {
        return player->getCounters().value(player->getPoisonCounterId())->getCount();
    }

    /// Player 0's @p attacker attacks player 1, who blocks with @p blocker (when given); nothing is dealt yet.
    void attackAndBlock(Server_Card *attacker, Server_Card *blocker)
    {
        game->setActivePhase(5);
        GameEventStorage ges;
        Command_DeclareAttacker declare;
        declare.set_card_id(attacker->getId());
        declare.set_defender_player_id(1);
        declare.set_defender_card_id(-1);
        ASSERT_EQ(players[0]->cmdDeclareAttacker(declare, rc, ges), Response::RespOk);
        Command_ConfirmCombat attackers;
        attackers.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(attackers, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attacker->getId());
            ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, ges), Response::RespOk);
    }

    /// Runs the damage command as the combat code does, without the command-level state-based actions.
    Response::ResponseCode dealRaw(GameEventStorage &ges, bool preview = false)
    {
        Command_DealCombatDamage cmd;
        cmd.set_preview(preview);
        return players[0]->cmdDealCombatDamage(cmd, rc, ges);
    }

    /// Runs the damage through the full command path, so the state-based actions run after it as in a game.
    Response::ResponseCode dealProcessed(GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_DealCombatDamage::ext);
        return players[0]->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode undoProcessed()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        GameEventStorage ges;
        return players[0]->processGameCommand(command, rc, ges);
    }

    const CombatAssignment *findAssignment(const Response_CombatDamagePlan &plan, int sourceCard, int targetCard)
    {
        for (const CombatAssignment &a : plan.assignment()) {
            if (a.source_card_id() == sourceCard && a.target_card_id() == targetCard) {
                return &a;
            }
        }
        return nullptr;
    }

    int refusedIssues(const Response_CombatDamagePlan &plan)
    {
        int refused = 0;
        for (const auto &issue : plan.issue()) {
            refused += issue.severity() == Response_CombatDamagePlan::Issue::REFUSED;
        }
        return refused;
    }
};

TEST_F(TrainT8_542Test, InfectCombatDamageToACreatureIsAMinusCounterNotDamage)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf", "1/1");
    Server_Card *bear = put(players[1], "Test Bear", "2/2");
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(bear, nullptr);
    attackAndBlock(elf, bear);

    // The plan no longer refuses: infect damage to a creature is planned as counters.
    GameEventStorage preview;
    ASSERT_EQ(dealRaw(preview, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    ASSERT_NE(plan, nullptr);
    EXPECT_TRUE(plan->can_deal());
    EXPECT_EQ(refusedIssues(*plan), 0);

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(dealt), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "M1M1"), 1);
    EXPECT_EQ(bear->getDamage(), 0) << "infect damage is not marked as damage";

    // One undo takes the counter back.
    ASSERT_EQ(undoProcessed(), Response::RespOk);
    EXPECT_EQ(countersOf(bear, "M1M1"), 0);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(TrainT8_542Test, WitherBlockersDamageIsMinusCountersOnTheAttacker)
{
    startGame();
    Server_Card *big = put(players[0], "Test Big", "5/5");
    Server_Card *ram = put(players[1], "Test Ram Gang", "3/3");
    ASSERT_NE(big, nullptr);
    ASSERT_NE(ram, nullptr);
    attackAndBlock(big, ram);

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(dealt), Response::RespOk);
    EXPECT_EQ(countersOf(big, "M1M1"), 3);
    EXPECT_EQ(big->getDamage(), 0) << "wither damage is not marked as damage";

    ASSERT_EQ(undoProcessed(), Response::RespOk);
    EXPECT_EQ(countersOf(big, "M1M1"), 0);
}

TEST_F(TrainT8_542Test, WitherCountersKillAnIndestructibleCreatureAtZeroToughness)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Golem", "3/3");
    Server_Card *ram = put(players[1], "Test Ram Gang", "3/3");
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(ram, nullptr);
    const int golemId = golem->getId();
    attackAndBlock(golem, ram);

    GameEventStorage dealt;
    ASSERT_EQ(dealProcessed(dealt), Response::RespOk);
    // Three -1/-1 counters leave a 0/0: the zero-toughness state-based action moves it, and indestructible
    // doesn't save it (that is not destruction).
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(golemId), nullptr);
}

TEST_F(TrainT8_542Test, InfectDeathtouchIsLethalEvenWhenTheCountersAreNot)
{
    startGame();
    Server_Card *stinger = put(players[0], "Test Stinger", "1/1");
    Server_Card *big = put(players[1], "Test Big", "5/5");
    ASSERT_NE(stinger, nullptr);
    ASSERT_NE(big, nullptr);
    const int bigId = big->getId();
    attackAndBlock(stinger, big);

    GameEventStorage dealt;
    ASSERT_EQ(dealProcessed(dealt), Response::RespOk);
    // One -1/-1 counter leaves it 4/4, but deathtouch damage is lethal all the same.
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(bigId), nullptr);
}

TEST_F(TrainT8_542Test, InfectToAPlayerStillPoisonsAndDoesNotCostLife)
{
    startGame();
    Server_Card *elf = put(players[0], "Test Elf", "1/1");
    ASSERT_NE(elf, nullptr);
    attackAndBlock(elf, nullptr);

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(dealt), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(TrainT8_542Test, InfectLifelinkGainsLifeWhenTheDamageIsCounters)
{
    startGame();
    Server_Card *leech = put(players[0], "Test Leech", "2/2");
    Server_Card *big = put(players[1], "Test Big", "5/5");
    ASSERT_NE(leech, nullptr);
    ASSERT_NE(big, nullptr);
    attackAndBlock(leech, big);

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(dealt), Response::RespOk);
    EXPECT_EQ(countersOf(big, "M1M1"), 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "lifelink still gains the damage dealt as counters";
}

TEST_F(TrainT8_542Test, MinusCounterReplacementsApplyToInfectCombatDamage)
{
    startGame();
    put(players[1], "Test Doubler"); // doubles -1/-1 counters put on its controller's permanents
    Server_Card *elf = put(players[0], "Test Elf", "1/1");
    Server_Card *big = put(players[1], "Test Big", "5/5");
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(big, nullptr);
    attackAndBlock(elf, big);

    GameEventStorage dealt;
    ASSERT_EQ(dealRaw(dealt), Response::RespOk);
    EXPECT_EQ(countersOf(big, "M1M1"), 2) << "the AddCounter replacement doubled the one counter";
}

TEST_F(TrainT8_542Test, ThePreviewShowsCounterLethality)
{
    startGame();
    Server_Card *ram = put(players[0], "Test Ram Gang", "3/3");
    Server_Card *ogre = put(players[1], "Test Ogre", "3/3");
    ASSERT_NE(ram, nullptr);
    ASSERT_NE(ogre, nullptr);
    attackAndBlock(ram, ogre);

    GameEventStorage preview;
    ASSERT_EQ(dealRaw(preview, true), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    ASSERT_NE(plan, nullptr);
    const CombatAssignment *toOgre = findAssignment(*plan, ram->getId(), ogre->getId());
    ASSERT_NE(toOgre, nullptr);
    EXPECT_TRUE(toOgre->lethal()) << "three -1/-1 counters reach a 3/3's toughness";
}

} // namespace
