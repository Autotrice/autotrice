/** @file t8_kw_combat_damage_division_test.cpp
 *  @brief T8 keyword combat-damage division: Butcher Orgg's free split and Cunning Giant's redirect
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"orgg",
     "Name:Test Orgg\nManaCost:4 R\nTypes:Creature Orgg\nPT:6/6\nK:You may assign CARDNAME's combat damage divided as "
     "you choose among defending player and/or any number of creatures they control.\n"},
    {"giant",
     "Name:Test Giant\nManaCost:5 R\nTypes:Creature Giant\nPT:4/4\nK:If CARDNAME is unblocked, you may have it "
     "assign its combat damage to a creature defending player controls.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Spider", "Test Orgg", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DivisionTest : public ::testing::Test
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
                                                                       {"Test Spider", "1/3"},
                                                                       {"Test Orgg", "6/6"},
                                                                       {"Test Giant", "4/4"}};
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

static void declare(Server_Player *p, Server_Card *c)
{
    Command_DeclareAttacker cmd;
    cmd.set_card_id(c->getId());
    cmd.set_defender_player_id(1);
    cmd.set_defender_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
}

static void block(Server_Player *p, Server_Card *blocker, Server_Card *attacker)
{
    Command_DeclareBlocker cmd;
    cmd.set_card_id(blocker->getId());
    cmd.set_attacker_player_id(0);
    cmd.set_attacker_card_id(attacker->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(p->cmdDeclareBlocker(cmd, rc, ges), Response::RespOk);
}

/// Attackers (player 0) are declared and confirmed, then each (blocker, attacker) pair blocks.
static void fight(Server_Game *game,
                  Server_Player *const *players,
                  const QList<Server_Card *> &attackers,
                  const QList<QPair<Server_Card *, Server_Card *>> &blocks)
{
    game->setActivePhase(5);
    for (Server_Card *attacker : attackers) {
        declare(players[0], attacker);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    Command_ConfirmCombat attackers_done;
    attackers_done.set_step(Command_ConfirmCombat::ATTACKERS);
    ASSERT_EQ(players[0]->cmdConfirmCombat(attackers_done, rc, ges), Response::RespOk);
    game->setActivePhase(6);
    for (const auto &pair : blocks) {
        block(players[1], pair.first, pair.second);
    }
    Command_ConfirmCombat blockers_done;
    blockers_done.set_step(Command_ConfirmCombat::BLOCKERS);
    ASSERT_EQ(players[1]->cmdConfirmCombat(blockers_done, rc, ges), Response::RespOk);
}

static Response::ResponseCode answerOption(Server_Game *game, Server_Player *player, int option)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        ADD_FAILURE() << "no question is open";
        return Response::RespContextError;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(pending->promptId);
    cmd->add_option(option);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

static Response::ResponseCode answerDivide(Server_Game *game, Server_Player *player, const QList<int> &amounts)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        ADD_FAILURE() << "no question is open";
        return Response::RespContextError;
    }
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
    cmd->set_prompt_id(pending->promptId);
    for (int amount : amounts) {
        cmd->add_amount(amount);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    return player->processGameCommand(command, rc, ges);
}

TEST_F(DivisionTest, ButcherOrggSplitsUnblockedDamageBetweenThePlayerAndACreature)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    put(players[1], "Test Bear");
    fight(game, players, {orgg}, {});
    EXPECT_NE(dealDamage(players[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the attacker's controller divides the damage";
    EXPECT_EQ(pending->responderId, 0);
    EXPECT_EQ(pending->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(pending->spec.total, 6);
    ASSERT_EQ(pending->spec.options.size(), 2); // the defending player, then the bear
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    ASSERT_EQ(answerDivide(game, players[0], {4, 2}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 4);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "the bear took lethal damage";
}

TEST_F(DivisionTest, ButcherOrggMayGiveAllItsDamageToACreatureAndNoneToThePlayer)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    put(players[1], "Test Bear");
    fight(game, players, {orgg}, {});
    dealDamage(players[0]);
    ASSERT_EQ(answerDivide(game, players[0], {0, 6}), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(DivisionTest, ButcherOrggBlockedMayStillSendItsDamageToThePlayer)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    Server_Card *spider = put(players[1], "Test Spider");
    fight(game, players, {orgg}, {{spider, orgg}});
    dealDamage(players[0]);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerDivide(game, players[0], {6, 0}), Response::RespOk); // all to the player
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 6);
    EXPECT_EQ(spider->getDamage(), 0);
    EXPECT_EQ(orgg->getDamage(), 1) << "the blocker still deals its damage";
}

TEST_F(DivisionTest, ButcherOrggWithNoCreatureToHitAsksNothing)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    fight(game, players, {orgg}, {});
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 6);
}

TEST_F(DivisionTest, CunningGiantUnblockedMayHitThePlayerAsUsual)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *bear = put(players[1], "Test Bear");
    fight(game, players, {giant}, {});
    dealDamage(players[0]);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerOption(game, players[0], 0), Response::RespOk); // the player, as usual
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 4);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DivisionTest, CunningGiantUnblockedMayHitACreatureInstead)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    put(players[1], "Test Bear");
    fight(game, players, {giant}, {});
    dealDamage(players[0]);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerOption(game, players[0], 1), Response::RespOk); // the bear
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(DivisionTest, CunningGiantBlockedDealsDamageAsUsualWithoutAsking)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Giant");
    Server_Card *spider = put(players[1], "Test Spider");
    put(players[1], "Test Bear");
    fight(game, players, {giant}, {{spider, giant}});
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(DivisionTest, ButcherOrggWithFourDefendingCreaturesAndASecondAttackerDealsAllDamage)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    Server_Card *spider = put(players[0], "Test Spider");
    QList<Server_Card *> defenders;
    for (int i = 0; i < 4; ++i) {
        defenders.append(put(players[1], "Test Bear"));
    }
    fight(game, players, {orgg, spider}, {});
    EXPECT_NE(dealDamage(players[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, 0);
    EXPECT_EQ(pending->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(pending->spec.total, 6);
    ASSERT_EQ(pending->spec.options.size(), 5); // the defending player and four creatures, with no split list cap
    // A total other than the power is refused and the question stays open.
    EXPECT_EQ(answerDivide(game, players[0], {1, 1, 1, 1, 1}), Response::RespContextError);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    // 2 to the player and 1 to each of the four creatures; the second attacker deals its 1 damage too.
    ASSERT_EQ(answerDivide(game, players[0], {2, 1, 1, 1, 1}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 2 - 1);
    for (Server_Card *defender : defenders) {
        EXPECT_EQ(defender->getDamage(), 1);
    }
}

TEST_F(DivisionTest, TheDivisionUndoesWithTheCombatDamage)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    Server_Card *bear = put(players[1], "Test Bear");
    fight(game, players, {orgg}, {});
    dealDamage(players[0]);
    ASSERT_EQ(answerDivide(game, players[0], {4, 2}), Response::RespOk);
    ASSERT_EQ(players[1]->getLifeTotal(), 36);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DivisionTest, ButcherOrggBlockedByACreatureThatLeftPlayMayStillHitThePlayer)
{
    startGame();
    Server_Card *orgg = put(players[0], "Test Orgg");
    Server_Card *spider = put(players[1], "Test Spider");
    fight(game, players, {orgg}, {{spider, orgg}});
    // The only creature the defender controls leaves the battlefield before combat damage.
    CardToMove move;
    move.set_card_id(spider->getId());
    GameEventStorage moveEvents;
    ASSERT_EQ(players[1]->moveCard(moveEvents, zone(players[1], ZoneNames::TABLE), {&move},
                                   zone(players[1], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 6) << "a blocked Orgg may assign all its damage to the player";
}

} // namespace
