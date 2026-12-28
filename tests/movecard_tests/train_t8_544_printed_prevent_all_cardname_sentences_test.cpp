/** @file train_t8_544_printed_prevent_all_cardname_sentences_test.cpp
 *  @brief T8-544: a printed `K:Prevent all [combat] damage that would be dealt to / by / to and dealt by CARDNAME.`
 *         is read like a granted one: the shield holds for non-combat damage (to), only in combat (combat), and for
 *         both directions (to and dealt by). A Debuff's loss still wins. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    // The three printed forms (K: lines), each on a creature.
    {"bulwark", "Name:Test Bulwark\nManaCost:2 W\nTypes:Creature Wall\nPT:2/4\n"
                "K:Prevent all damage that would be dealt to CARDNAME.\n"},
    {"aegis", "Name:Test Aegis\nManaCost:1 W\nTypes:Creature Wall\nPT:1/4\n"
              "K:Prevent all combat damage that would be dealt to CARDNAME.\n"},
    {"fogbank", "Name:Test Fogbank\nManaCost:1 U\nTypes:Creature Wall\nPT:2/2\n"
                "K:Prevent all combat damage that would be dealt to and dealt by CARDNAME.\n"},
    {"bystander", "Name:Test Bystander\nManaCost:1 W\nTypes:Creature Soldier\nPT:1/1\n"
                  "K:Prevent all combat damage that would be dealt by CARDNAME.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ox", "Name:Test Ox\nManaCost:2 G\nTypes:Creature Ox\nPT:2/5\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R\nTypes:Creature Ogre\nPT:3/3\n"},
    // A static grant of the same sentence: the shield is read from the board, not only from a Pump.
    {"aura", "Name:Test Aura\nManaCost:1 W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Prevent all damage that would be dealt to "
             "CARDNAME.\n"},
    // Non-combat damage and the Debuff that takes the shield away.
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"strip", "Name:Test Strip\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Debuff | ValidTgts$ Creature | Keywords$ Prevent all damage that would be dealt to CARDNAME.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bulwark", "Test Aegis", "Test Fogbank", "Test Bystander", "Test Bear", "Test Ox",
                             "Test Ogre", "Test Aura", "Test Bolt", "Test Strip"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT8_544Test : public ::testing::Test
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
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        static const QMap<QString, QString> pts = {
            {"Test Bulwark", "2/4"}, {"Test Aegis", "1/4"}, {"Test Fogbank", "2/2"}, {"Test Bystander", "1/1"},
            {"Test Bear", "2/2"},    {"Test Ox", "2/5"},    {"Test Ogre", "3/3"}};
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
                            moved->setPT(pts.value(name));
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Casts @p spellName (player 0, no mana is paid in these tests) at @p target and resolves it.
    void castAt(const QString &spellName, Server_Card *target)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        Command_CreateArrow arrowCmd;
        arrowCmd.set_start_player_id(players[0]->getPlayerId());
        arrowCmd.set_start_zone(ZoneNames::STACK);
        arrowCmd.set_start_card_id(spell->getId());
        arrowCmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        arrowCmd.set_target_zone(ZoneNames::TABLE);
        arrowCmd.set_target_card_id(target->getId());
        GameEventStorage arrowGes;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrowCmd, rc, arrowGes), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    }

    /// Player 0's @p attacker attacks player 1, who blocks with @p blocker (when given), and the damage step is run.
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
        GameEventStorage damage;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(Command_DealCombatDamage(), rc, damage), Response::RespOk);
    }
};

TEST_F(TrainT8_544Test, PrintedAnyDamagePreventionStopsNonCombatDamage)
{
    startGame();
    Server_Card *bulwark = put(players[0], "Test Bulwark");
    ASSERT_NE(bulwark, nullptr);
    castAt("Test Bolt", bulwark);
    EXPECT_EQ(bulwark->getDamage(), 0) << "the printed shield prevents the burn";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bulwark->getId()), bulwark) << "and it survives";
}

TEST_F(TrainT8_544Test, WithoutTheShieldTheBurnDamages)
{
    startGame();
    Server_Card *ox = put(players[0], "Test Ox");
    ASSERT_NE(ox, nullptr);
    castAt("Test Bolt", ox);
    EXPECT_EQ(ox->getDamage(), 3);
}

TEST_F(TrainT8_544Test, PrintedCombatOnlyPreventionDoesNotStopNonCombatDamage)
{
    startGame();
    Server_Card *aegis = put(players[0], "Test Aegis");
    ASSERT_NE(aegis, nullptr);
    castAt("Test Bolt", aegis);
    EXPECT_EQ(aegis->getDamage(), 3) << "the combat prefix applies only when combat is true";
}

TEST_F(TrainT8_544Test, PrintedAnyDamagePreventionAlsoStopsCombatDamageToABlocker)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Ox");
    Server_Card *bulwark = put(players[1], "Test Bulwark");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(bulwark, nullptr);
    attackAndBlock(attacker, bulwark);
    EXPECT_EQ(bulwark->getDamage(), 0);
    EXPECT_EQ(attacker->getDamage(), 2) << "the Bulwark still deals its 2";
}

TEST_F(TrainT8_544Test, PrintedCombatOnlyPreventionStopsCombatDamageToABlocker)
{
    startGame();
    Server_Card *attacker = put(players[0], "Test Bear");
    Server_Card *aegis = put(players[1], "Test Aegis");
    ASSERT_NE(attacker, nullptr);
    ASSERT_NE(aegis, nullptr);
    attackAndBlock(attacker, aegis);
    EXPECT_EQ(aegis->getDamage(), 0);
    EXPECT_EQ(attacker->getDamage(), 1) << "the Aegis still deals its 1";
}

TEST_F(TrainT8_544Test, PrintedCombatToAndByStopsBothDirections)
{
    startGame();
    Server_Card *ox = put(players[0], "Test Ox");
    Server_Card *fogbank = put(players[1], "Test Fogbank");
    ASSERT_NE(ox, nullptr);
    ASSERT_NE(fogbank, nullptr);
    attackAndBlock(ox, fogbank);
    EXPECT_EQ(fogbank->getDamage(), 0) << "damage to the Fogbank";
    EXPECT_EQ(ox->getDamage(), 0) << "damage dealt by the Fogbank";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCard(fogbank->getId()), fogbank) << "the Fogbank survives";
}

TEST_F(TrainT8_544Test, PrintedCombatByPreventionStopsAnAttackersDamageToThePlayer)
{
    startGame();
    Server_Card *fogbank = put(players[0], "Test Fogbank");
    ASSERT_NE(fogbank, nullptr);
    attackAndBlock(fogbank, nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(TrainT8_544Test, PrintedAnyDamagePreventionOfADifferentCardDoesNotShield)
{
    startGame();
    put(players[1], "Test Bulwark");
    Server_Card *ox = put(players[0], "Test Ox");
    ASSERT_NE(ox, nullptr);
    castAt("Test Bolt", ox);
    EXPECT_EQ(ox->getDamage(), 3);
}

TEST_F(TrainT8_544Test, StaticGrantedSentenceIsReadFromTheBoard)
{
    startGame();
    put(players[0], "Test Aura");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    castAt("Test Bolt", bear);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId()), bear) << "the Bear survives";
}

TEST_F(TrainT8_544Test, DebuffLossWinsOverThePrintedShield)
{
    startGame();
    Server_Card *bulwark = put(players[0], "Test Bulwark");
    ASSERT_NE(bulwark, nullptr);
    castAt("Test Strip", bulwark);
    castAt("Test Bolt", bulwark);
    EXPECT_EQ(bulwark->getDamage(), 3) << "the loss wins over the printed keyword";
}

} // namespace
