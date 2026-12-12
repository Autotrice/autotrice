/** @file combat_assign_unblocked_test.cpp
 *  @brief Tests for `Mode$ AssignCombatDamageAsUnblocked`. Scripts are made-up cards in
 * Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_combat_changed.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_joined.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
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
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"duelist", "Name:Test Duelist\nManaCost:2 W\nTypes:Creature Knight\nPT:3/1\n"},
    {"star", "Name:Test Star\nManaCost:1 G\nTypes:Creature Wurm\nPT:*/2\n"},
    {"thorn", "Name:Test Thorn\nManaCost:1 G\nTypes:Creature Elemental\nPT:2/2\n"
              "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True\n"},
    {"slip", "Name:Test Slip\nManaCost:1 G\nTypes:Creature Elemental\nPT:2/2\n"
             "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self\n"},
    {"behemoth", "Name:Test Behemoth\nManaCost:5 G G\nTypes:Creature Beast\nPT:4/4\n"
                 "S:Mode$ AssignCombatDamageAsUnblocked | IsPresent$ Card.Self+attacking | ValidCard$ Creature.YouCtrl\n"},
    {"gated", "Name:Test Gated\nManaCost:1 G\nTypes:Creature Elemental\nPT:2/2\n"
              "S:Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Condition$ Bogus\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Spider", "Test Thorn", "Test Slip", "Test Behemoth", "Test Gated"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class AssignUnblockedTest : public ::testing::Test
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

    bool commanderRules = false;

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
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
                            // The server only knows P/T from the client's card database; tests set it.
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"},    {"Test Ogre", "3/3"},     {"Test Striker", "2/2"},
                                {"Test Duelist", "3/1"}, {"Test Vampire", "2/3"},  {"Test Plague Rat", "2/2"},
                                {"Test Toxic", "1/1"},   {"Test Star", "*/2"},     {"Test Wall", "0/4"},     {"Test Thorn", "2/2"},
                                {"Test Slip", "2/2"},    {"Test Behemoth", "4/4"}, {"Test Gated", "2/2"},    {"Test Spider", "1/3"},  {"Test Trampler", "4/4"}, {"Test Assassin", "1/1"},
                                {"Test Golem", "3/3"}};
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

    static Response::ResponseCode declare(Server_Player *player,
                                          const Server_Card *card,
                                          int defenderPlayer,
                                          GameEventStorage &ges,
                                          int defenderCard = -1,
                                          bool force = false,
                                          bool remove = false)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defenderPlayer);
        cmd.set_defender_card_id(defenderCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareAttacker(cmd, rc, ges);
    }

    static Response::ResponseCode confirm(Server_Player *player, GameEventStorage &ges, bool unconfirm = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::ATTACKERS);
        cmd.set_unconfirm(unconfirm);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    static Response::ResponseCode block(Server_Player *player,
                                        const Server_Card *card,
                                        int attackerPlayer,
                                        int attackerCard,
                                        GameEventStorage &ges,
                                        bool force = false,
                                        bool remove = false)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_attacker_player_id(attackerPlayer);
        cmd.set_attacker_card_id(attackerCard);
        cmd.set_force(force);
        cmd.set_remove(remove);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    static Response::ResponseCode
    confirmBlocks(Server_Player *player, GameEventStorage &ges, bool unconfirm = false, bool force = false)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        cmd.set_unconfirm(unconfirm);
        cmd.set_force(force);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Declares @p attacker (player 0) at player 1, confirms the attackers and moves to declare blockers.
    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            declareOk(card);
        }
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        ASSERT_TRUE(game->getCombat().isActive());
    }

    /// Declares @p card against player 1 and expects it to work.
    void declareOk(Server_Card *card, int defender = 1, int defenderCard = -1)
    {
        GameEventStorage ges;
        ASSERT_EQ(declare(players[0], card, defender, ges, defenderCard), Response::RespOk);
    }

};

static Response::ResponseCode dealDamage(Server_Player *player)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage cmd;
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

} // namespace

TEST_F(AssignUnblockedTest, MandatoryStaticSendsBlockedDamageToThePlayer)
{
    startGame();
    Server_Card *slip = put(players[0], "Test Slip");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({slip});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, slip->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2);
    EXPECT_EQ(spider->getDamage(), 0);
    EXPECT_EQ(slip->getDamage(), 1); // the blocker still deals its damage
}

TEST_F(AssignUnblockedTest, OptionalStaticKeepsTheBlockedDefault)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({thorn});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, thorn->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(spider->getDamage(), 2);
}

TEST_F(AssignUnblockedTest, OptionalStaticIsNotApplied)
{
    startGame();
    Server_Card *thorn = put(players[0], "Test Thorn");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({thorn});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, thorn->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    EXPECT_FALSE(combatAssignsAsUnblocked(game, server.library, thorn, 0));
    EXPECT_FALSE(combatAssignsAsUnblocked(game, server.library, thorn, 0));
}

TEST_F(AssignUnblockedTest, IsPresentAttackingConditionAppliesToAllOwnAttackers)
{
    startGame();
    Server_Card *behemoth = put(players[0], "Test Behemoth");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spider = put(players[1], "Test Spider");
    ASSERT_NE(behemoth, nullptr);
    EXPECT_FALSE(combatAssignsAsUnblocked(game, server.library, bear, 0));
    attackAndAdvance({behemoth, bear});
    EXPECT_TRUE(combatAssignsAsUnblocked(game, server.library, bear, 0));
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, bear->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 4 - 2);
    EXPECT_EQ(spider->getDamage(), 0);
}

TEST_F(AssignUnblockedTest, UnsupportedConditionIsNotApplied)
{
    startGame();
    Server_Card *gated = put(players[0], "Test Gated");
    Server_Card *spider = put(players[1], "Test Spider");
    attackAndAdvance({gated});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], spider, 0, gated->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(players[1], b), Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(AssignUnblockedTest, AutomationOffAppliesNothing)
{
    startGame(false);
    Server_Card *slip = put(players[0], "Test Slip");
    EXPECT_FALSE(combatAssignsAsUnblocked(game, server.library, slip, 0));
}
