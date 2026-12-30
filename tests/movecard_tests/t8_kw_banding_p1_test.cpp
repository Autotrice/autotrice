/** @file t8_kw_banding_p1_test.cpp
 *  @brief T8 Banding p1: attackers with banding form a band when declared; blocking one member blocks the band
 *         Uses made-up scripts only.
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
#include <QMap>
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"banded", "Name:Test Banded\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"banded2", "Name:Test Banded Two\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"banded_menace", "Name:Test Banded Menace\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\nK:Menace\n"},
    {"banded_knight", "Name:Test Banded Knight\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Banding\n"},
    {"banded_knight2", "Name:Test Banded Knight Two\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Banding\n"},
    {"knight", "Name:Test Knight\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Bands with other:Knight:knights\n"},
    {"knight2", "Name:Test Knight Two\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\n"},
    {"false_captain", "Name:Test False Captain\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Bands with "
                      "other:Creature.Legendary:legendary creatures\n"},
    {"opponent_ox", "Name:Test Ox\nManaCost:2 W\nTypes:Creature Ox\nPT:2/2\n"
                    "S:Mode$ Continuous | AffectedDefined$ Self | CanBlockAmount$ 1\n"},
    {"captain", "Name:Test Captain\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\nK:Bands with "
                "other:Creature.Legendary:legendary creatures\n"},
    {"legend", "Name:Test Legend\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\n"},
    {"legend2", "Name:Test Legend Two\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Banded", "Test Banded Two", "Test Banded Menace", "Test Banded Knight",
                             "Test Banded Knight Two", "Test Knight", "Test Knight Two", "Test False Captain",
                             "Test Captain", "Test Legend", "Test Legend Two", "Test Spider", "Test Ox"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BandingP1Test : public ::testing::Test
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
                            static const QMap<QString, QString> pts = {{"Test Bear", "2/2"},
                                                                       {"Test Banded", "2/2"},
                                                                       {"Test Banded Two", "2/2"},
                                                                       {"Test Banded Menace", "2/2"},
                                                                       {"Test Banded Knight", "2/2"},
                                                                       {"Test Banded Knight Two", "2/2"},
                                                                       {"Test Knight", "2/2"},
                                                                       {"Test Knight Two", "2/2"},
                                                                       {"Test False Captain", "2/2"},
                                                                       {"Test Captain", "2/2"},
                                                                       {"Test Legend", "2/2"},
                                                                       {"Test Legend Two", "2/2"},
                                                                       {"Test Ox", "2/2"},
                                                                       {"Test Spider", "1/3"}};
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
};

static Response::ResponseCode dealDamage(Server_Player *player)
{
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage cmd;
    return player->cmdDealCombatDamage(cmd, rc, ges);
}

/// Player 0 attacks player 1 with @p attacker and player 1 blocks it with @p blocker.
static void runBlock(Server_Game *game, Server_Player *const *players, Server_Card *attacker, Server_Card *blocker)
{
    game->setActivePhase(5);
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(attacker->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    Command_DeclareBlocker cmd;
    cmd.set_card_id(blocker->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(attacker->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
}

static void declare(Server_Player *p, Server_Card *c, bool remove = false, bool noBand = false)
{
    Command_DeclareAttacker cmd;
    cmd.set_card_id(c->getId());
    cmd.set_defender_player_id(1);
    cmd.set_defender_card_id(-1);
    cmd.set_remove(remove);
    cmd.set_no_band(noBand);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
}

static int bandOf(Server_Game *game, Server_Card *c)
{
    const CombatAttack *a = game->getCombat().findAttack(0, c->getId());
    return a ? a->bandId : -1;
}

TEST_F(BandingP1Test, TwoBandingAttackersFormABand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(5);
    declare(players[0], a);
    EXPECT_EQ(bandOf(game, a), 0) << "a lone banding creature is no band";
    declare(players[0], b);
    declare(players[0], bear);
    EXPECT_NE(bandOf(game, a), 0);
    EXPECT_EQ(bandOf(game, a), bandOf(game, b));
    EXPECT_EQ(bandOf(game, bear), 0);
}

TEST_F(BandingP1Test, UndeclaringBreaksTheBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    ASSERT_NE(bandOf(game, a), 0);
    declare(players[0], b, true);
    EXPECT_EQ(bandOf(game, a), 0);
}

TEST_F(BandingP1Test, BandsWithOtherBandsWithAKnight)
{
    startGame();
    Server_Card *knight = put(players[0], "Test Knight");
    Server_Card *other = put(players[0], "Test Knight Two");
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(5);
    declare(players[0], knight);
    declare(players[0], bear);
    EXPECT_EQ(bandOf(game, knight), 0);
    declare(players[0], other);
    EXPECT_NE(bandOf(game, knight), 0);
    EXPECT_EQ(bandOf(game, knight), bandOf(game, other));
    EXPECT_EQ(bandOf(game, bear), 0);
}

TEST_F(BandingP1Test, BlockingOneMemberBlocksTheWholeBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *spider = put(players[1], "Test Spider");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    Command_ConfirmCombat confirm;
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    Command_DeclareBlocker cmd;
    cmd.set_card_id(spider->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(a->getId());
    ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
    const CombatAttack *other = game->getCombat().findAttack(0, b->getId());
    ASSERT_NE(other, nullptr);
    EXPECT_TRUE(other->blocked);
    EXPECT_EQ(other->blockers.size(), 1);
}

TEST_F(BandingP1Test, BandsWithOtherReadsAForgeSelectorAndTakesEveryPartner)
{
    startGame();
    Server_Card *captain = put(players[0], "Test Captain");
    Server_Card *legend = put(players[0], "Test Legend");
    Server_Card *legend2 = put(players[0], "Test Legend Two");
    Server_Card *bear = put(players[0], "Test Bear");
    game->setActivePhase(5);
    declare(players[0], captain);
    declare(players[0], bear);
    declare(players[0], legend);
    declare(players[0], legend2);
    EXPECT_NE(bandOf(game, captain), 0);
    EXPECT_EQ(bandOf(game, captain), bandOf(game, legend));
    EXPECT_EQ(bandOf(game, captain), bandOf(game, legend2));
    EXPECT_EQ(bandOf(game, bear), 0);
}

TEST_F(BandingP1Test, TakingBackABlockLeavesTheWholeBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *spider = put(players[1], "Test Spider");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    CombatState &combat = game->getCombat();
    ASSERT_TRUE(combat.setBlocker(0, a->getId(), 1, spider->getId(), false));
    ASSERT_TRUE(combat.findAttack(0, b->getId())->blocked);
    ASSERT_TRUE(combat.removeBlock(0, a->getId(), 1, spider->getId()));
    EXPECT_FALSE(combat.findAttack(0, a->getId())->blocked);
    EXPECT_FALSE(combat.findAttack(0, b->getId())->blocked);
    EXPECT_TRUE(combat.findAttack(0, b->getId())->blockers.isEmpty());
}

TEST_F(BandingP1Test, ASurvivorOfAnEmptiedBandKeepsNoBandId)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *c = put(players[0], "Test Captain");
    Server_Card *legend = put(players[0], "Test Legend");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    declare(players[0], c);
    declare(players[0], legend);
    ASSERT_NE(bandOf(game, legend), 0);
    // The captain's band (with the legend) is dissolved when the captain leaves combat.
    game->getCombat().removeCard(0, c->getId());
    EXPECT_EQ(bandOf(game, legend), 0);
    EXPECT_EQ(bandOf(game, a), bandOf(game, b));
    EXPECT_NE(bandOf(game, a), 0);
}

TEST_F(BandingP1Test, TwoBandingAttackersCanChooseNotToBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    game->setActivePhase(5);
    declare(players[0], a, false, true);
    declare(players[0], b, false, true);
    EXPECT_EQ(bandOf(game, a), 0);
    EXPECT_EQ(bandOf(game, b), 0);
}

TEST_F(BandingP1Test, OneBandingAttackerCanDeclineTheBandOfAnother)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    game->setActivePhase(5);
    declare(players[0], a, false, true);
    declare(players[0], b);
    EXPECT_EQ(bandOf(game, a), 0);
    EXPECT_EQ(bandOf(game, b), 0);
}

TEST_F(BandingP1Test, SingleBlockerOnANonMenaceBandMemberIsLegal)
{
    startGame();
    Server_Card *menace = put(players[0], "Test Banded Menace");
    Server_Card *plain = put(players[0], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    game->setActivePhase(5);
    declare(players[0], menace);
    declare(players[0], plain);
    ASSERT_NE(bandOf(game, menace), 0);
    ASSERT_EQ(bandOf(game, menace), bandOf(game, plain));
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_DeclareBlocker cmd;
        cmd.set_card_id(spider->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(plain->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        EXPECT_TRUE(game->getCombat().findAttack(0, menace->getId())->blocked);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    EXPECT_TRUE(game->getCombat().getBlockersConfirmed());
}

TEST_F(BandingP1Test, SingleBlockerOnTheMenaceBandMemberIsStillRefused)
{
    startGame();
    Server_Card *menace = put(players[0], "Test Banded Menace");
    Server_Card *plain = put(players[0], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    game->setActivePhase(5);
    declare(players[0], menace);
    declare(players[0], plain);
    ASSERT_EQ(bandOf(game, menace), bandOf(game, plain));
    ASSERT_NE(bandOf(game, menace), 0);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_DeclareBlocker cmd;
        cmd.set_card_id(spider->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(menace->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_NE(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    EXPECT_FALSE(game->getCombat().getBlockersConfirmed());
}

TEST_F(BandingP1Test, ABandUsesOneBlockOfACreatureThatCanBlockTwo)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ox = put(players[1], "Test Ox");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    declare(players[0], bear);
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    ASSERT_NE(bandOf(game, a), 0);
    ASSERT_EQ(bandOf(game, a), bandOf(game, b));
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_DeclareBlocker cmd;
        cmd.set_card_id(ox->getId());
        cmd.set_attacker_player_id(0);
        cmd.set_attacker_card_id(a->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(game->getCombat().blockedAttackCount(1, ox->getId()), 1);
        EXPECT_EQ(game->getCombat().blockedCreatureCount(1, ox->getId()), 2);
        cmd.set_attacker_card_id(bear->getId());
        ASSERT_EQ(players[1]->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
        EXPECT_EQ(game->getCombat().blockedAttackCount(1, ox->getId()), 2);
    }
}

TEST_F(BandingP1Test, BandsWithOtherNeedsTheQualityOnTheCreature)
{
    startGame();
    Server_Card *captain = put(players[0], "Test False Captain");
    Server_Card *legend = put(players[0], "Test Legend");
    game->setActivePhase(5);
    declare(players[0], captain);
    declare(players[0], legend);
    EXPECT_EQ(bandOf(game, captain), 0);
    EXPECT_EQ(bandOf(game, legend), 0);
}

TEST_F(BandingP1Test, ABandsWithOtherBandDoesNotMergeWithABandingBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded Knight");
    Server_Card *b = put(players[0], "Test Banded Knight Two");
    Server_Card *knight = put(players[0], "Test Knight");
    game->setActivePhase(5);
    declare(players[0], a);
    declare(players[0], b);
    declare(players[0], knight);
    ASSERT_NE(bandOf(game, a), 0);
    EXPECT_EQ(bandOf(game, a), bandOf(game, b));
    EXPECT_EQ(bandOf(game, knight), 0);
}

} // namespace
