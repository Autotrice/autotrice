/** @file combat_toxic_test.cpp
 *  @brief Combat damage from a creature with Toxic: Combat damage from a creature with Toxic
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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
    {"rat", "Name:Test Rat\nManaCost:1 B\nTypes:Creature Rat\nPT:2/2\nK:Toxic:1\n"},
    {"viper", "Name:Test Viper\nManaCost:1 B\nTypes:Creature Snake\nPT:3/3\nK:Toxic:2\nK:Toxic:1\n"},
    {"vague", "Name:Test Vague\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\nK:Toxic\n"},
    {"wall", "Name:Test Wall\nManaCost:1 W\nTypes:Creature Wall\nPT:0/4\nK:Defender\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Rat", "Test Viper", "Test Vague", "Test Wall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

constexpr int kDeclareAttackers = 5;
constexpr int kDeclareBlockers = 6;

class CombatToxicTest : public ::testing::Test
{
protected:
    QuietRng testRng;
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    static int poisonOf(Server_Player *player)
    {
        return player->getCounters().value(player->getPoisonCounterId())->getCount();
    }

    /// Puts a creature of player 0 on the battlefield with the power/toughness the server would read from the card
    /// database.
    Server_Card *attacker(const QString &name, const char *pt)
    {
        Server_Card *card = put(players[0], name);
        card->setPT(pt);
        return card;
    }

    void attackAndAdvance(const QList<Server_Card *> &attackers)
    {
        game->setActivePhase(kDeclareAttackers);
        for (Server_Card *card : attackers) {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(card->getId());
            cmd.set_defender_player_id(1);
            cmd.set_defender_card_id(-1);
            ResponseContainer rc(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
    }

    Response::ResponseCode block(Server_Player *player, Server_Card *blocker, int attackerCard, GameEventStorage &ges)
    {
        Command_DeclareBlocker cmd;
        cmd.set_card_id(blocker->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(attackerCard);
        ResponseContainer rc(0);
        return player->cmdDeclareBlocker(cmd, rc, ges);
    }

    Response::ResponseCode confirmBlocks(GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(Command_ConfirmCombat::BLOCKERS);
        ResponseContainer rc(0);
        return players[1]->cmdConfirmCombat(cmd, rc, ges);
    }

    void confirmNoBlocks()
    {
        GameEventStorage ges;
        ASSERT_EQ(confirmBlocks(ges), Response::RespOk);
    }

    Response::ResponseCode deal(GameEventStorage &ges)
    {
        Command_DealCombatDamage cmd;
        ResponseContainer rc(0);
        return players[0]->cmdDealCombatDamage(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(CombatToxicTest, UnblockedToxicDealsDamageAndPoison)
{
    startGame(true);
    Server_Card *rat = attacker("Test Rat", "2/2");
    attackAndAdvance({rat});
    confirmNoBlocks();
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(poisonOf(players[1]), 1);

    // One undo takes back the damage and the poison together.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(CombatToxicTest, SeveralToxicInstancesAdd)
{
    startGame(true);
    Server_Card *viper = attacker("Test Viper", "3/3");
    attackAndAdvance({viper});
    confirmNoBlocks();
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(poisonOf(players[1]), 3);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(CombatToxicTest, ToxicAddsToTheOtherAttackersDamage)
{
    startGame(true);
    Server_Card *rat = attacker("Test Rat", "2/2");
    Server_Card *bear = attacker("Test Bear", "2/2");
    attackAndAdvance({rat, bear});
    confirmNoBlocks();
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(poisonOf(players[1]), 1);
}

TEST_F(CombatToxicTest, PlanShowsThePoisonInTheTotals)
{
    startGame(true);
    Server_Card *viper = attacker("Test Viper", "3/3");
    attackAndAdvance({viper});
    confirmNoBlocks();
    Command_DealCombatDamage cmd;
    cmd.set_preview(true);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
    const auto *plan = static_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
    EXPECT_TRUE(plan->can_deal());
    int poison = 0;
    for (const auto &total : plan->total()) {
        if (total.player_id() == 1) {
            poison = total.poison_delta();
        }
    }
    EXPECT_EQ(poison, 3);
    EXPECT_EQ(poisonOf(players[1]), 0); // a preview changes nothing
}

TEST_F(CombatToxicTest, BlockedToxicCreatureGivesNoPoison)
{
    startGame(true);
    Server_Card *rat = attacker("Test Rat", "2/2");
    Server_Card *wall = put(players[1], "Test Wall");
    wall->setPT("0/4");
    attackAndAdvance({rat});
    GameEventStorage b;
    ASSERT_EQ(block(players[1], wall, rat->getId(), b), Response::RespOk);
    ASSERT_EQ(confirmBlocks(b), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(poisonOf(players[1]), 0);
    EXPECT_EQ(wall->getDamage(), 2);
}

TEST_F(CombatToxicTest, ToxicWithoutAReadableAmountStaysManual)
{
    startGame(true);
    Server_Card *vague = attacker("Test Vague", "2/2");
    attackAndAdvance({vague});
    confirmNoBlocks();
    GameEventStorage ges;
    EXPECT_EQ(deal(ges), Response::RespContextError);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(CombatToxicTest, ExplicitAssignmentsAddThePoisonToo)
{
    startGame(true);
    Server_Card *rat = attacker("Test Rat", "2/2");
    attackAndAdvance({rat});
    confirmNoBlocks();
    Command_DealCombatDamage cmd;
    CombatAssignment *a = cmd.add_assignments();
    a->set_source_player_id(0);
    a->set_source_card_id(rat->getId());
    a->set_target_player_id(1);
    a->set_amount(2);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(poisonOf(players[1]), 1); // CR 702.164, #4679
}

TEST_F(CombatToxicTest, ToxicPoisonsOutsideCommanderToo)
{
    startGame(false); // #2282: the poison counter exists in every format
    ASSERT_NE(players[1]->getPoisonCounterId(), -1);
    Server_Card *rat = attacker("Test Rat", "2/2");
    attackAndAdvance({rat});
    confirmNoBlocks();
    GameEventStorage ges;
    ASSERT_EQ(deal(ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(poisonOf(players[1]), 1);
}

TEST_F(CombatToxicTest, RefusedWhenTheGameDoesNotAutomate)
{
    startGame(false, false);
    GameEventStorage ges;
    EXPECT_EQ(deal(ges), Response::RespFunctionNotAllowed);
}

} // namespace
