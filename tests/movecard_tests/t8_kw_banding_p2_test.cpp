/** @file t8_kw_banding_p1_test.cpp
 *  @brief T8 Banding p2: the damage of a banded fight is divided by the banding side (CR 702.22j/k)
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
    {"banded", "Name:Test Banded\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"banded2", "Name:Test Banded Two\nManaCost:1 W\nTypes:Creature Soldier\nPT:2/2\nK:Banding\n"},
    {"knight", "Name:Test Knight\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Bands with other:Knight:knights\n"},
    {"knight2", "Name:Test Knight Two\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\n"},
    {"captain", "Name:Test Captain\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\nK:Bands with "
                "other:Creature.Legendary:legendary creatures\n"},
    {"legend", "Name:Test Legend\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\n"},
    {"legend2", "Name:Test Legend Two\nManaCost:1 W\nTypes:Legendary Creature Soldier\nPT:2/2\n"},
    {"wildtrampler", "Name:Test Wild Trampler\nManaCost:1 G\nTypes:Creature Beast\nPT:3/3\nK:Trample\n"},
    {"trampler", "Name:Test Trampler\nManaCost:1 W\nTypes:Creature Soldier\nPT:3/3\nK:Banding\nK:Trample\n"},
    {"banded_giant", "Name:Test Banded Giant\nManaCost:4 W\nTypes:Creature Giant Soldier\nPT:6/6\nK:Banding\n"},
    {"spider", "Name:Test Spider\nManaCost:2 G\nTypes:Creature Spider\nPT:1/3\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Banded", "Test Banded Two", "Test Knight", "Test Knight Two",
                             "Test Captain", "Test Legend", "Test Legend Two", "Test Spider", "Test Trampler",
                             "Test Wild Trampler", "Test Banded Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BandingP2Test : public ::testing::Test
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
                            static const QMap<QString, QString> pts = {
                                {"Test Bear", "2/2"},     {"Test Banded", "2/2"},        {"Test Banded Two", "2/2"},
                                {"Test Knight", "2/2"},   {"Test Knight Two", "2/2"},    {"Test Spider", "1/3"},
                                {"Test Trampler", "3/3"}, {"Test Wild Trampler", "3/3"}, {"Test Banded Giant", "6/6"}};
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

TEST_F(BandingP2Test, ALoneBandingAttackerWithOneBlockerDealsItsDamageAtOnce)
{
    startGame();
    Server_Card *banded = put(players[0], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    fight(game, players, {banded}, {{spider, banded}});
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(spider->getDamage(), 2);
    EXPECT_EQ(banded->getDamage(), 1);
}

TEST_F(BandingP2Test, TheDefendingPlayerDividesTheDamageOfAnAttackerBlockedByABandingCreature)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *wall = put(players[1], "Test Banded");
    Server_Card *spare = put(players[1], "Test Bear");
    fight(game, players, {bear}, {{wall, bear}, {spare, bear}});
    dealDamage(players[0]);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the defending player has a choice to make";
    EXPECT_EQ(pending->responderId, 1);
    EXPECT_EQ(pending->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(pending->spec.total, 2);
    ASSERT_EQ(pending->spec.options.size(), 2);
    // In blocker order: 0 to the banding blocker, 2 to the other bear.
    ASSERT_EQ(answerDivide(game, players[1], {0, 2}), Response::RespOk);
    EXPECT_EQ(wall->getDamage(), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "the other blocker took lethal damage";
}

TEST_F(BandingP2Test, ABandingAttackerBlockedByNonBandingCreaturesStillDividesItsOwnDamage)
{
    startGame();
    Server_Card *banded = put(players[0], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    Server_Card *bear = put(players[1], "Test Bear");
    fight(game, players, {banded}, {{spider, banded}, {bear, banded}});
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no blocker has banding: nobody is asked";
    EXPECT_EQ(spider->getDamage(), 2) << "lethal-first: the first blocker takes it all";
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(BandingP2Test, ABandsWithOtherBlockerNeedsAPartnerOfItsQualityToHandOverTheDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[1], "Test Knight");
    Server_Card *other = put(players[1], "Test Bear");
    fight(game, players, {bear}, {{knight, bear}, {other, bear}});
    ASSERT_EQ(dealDamage(players[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no Knight beside it: nobody is asked";
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "lethal-first: the first blocker dies";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Knight");
}

TEST_F(BandingP2Test, ABandsWithOtherBlockerAndAMatchingQualityBlockerHandOverTheDamage)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *knight = put(players[1], "Test Knight");
    Server_Card *knight2 = put(players[1], "Test Knight Two");
    fight(game, players, {bear}, {{knight, bear}, {knight2, bear}});
    dealDamage(players[0]);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, 1);
}

TEST_F(BandingP2Test, TheAttackingPlayerDividesTheDamageOfABlockerBlockingABandingCreature)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *wall = put(players[1], "Test Bear"); // the blocker itself has no banding
    fight(game, players, {a, b}, {{wall, a}});
    ASSERT_TRUE(game->getCombat().findAttack(0, b->getId())->blocked) << "the band is blocked as a unit";
    dealDamage(players[0]);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, 0);
    EXPECT_EQ(pending->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(pending->spec.total, 2);
    ASSERT_EQ(pending->spec.options.size(), 2);
    // The blocker's 2 damage splits among the band: 0 to the first member, 2 to the second.
    ASSERT_EQ(answerDivide(game, players[0], {0, 2}), Response::RespOk);
    EXPECT_EQ(a->getDamage(), 0) << "the first member took none of it";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the second member took lethal damage";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "the band's 4 damage killed the blocker";
}

TEST_F(BandingP2Test, ASixPowerBandingAttackerBlockedByThreeDividesAndRefusesAWrongTotal)
{
    startGame();
    Server_Card *giant = put(players[0], "Test Banded Giant");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *banded = put(players[1], "Test Banded");
    Server_Card *spider = put(players[1], "Test Spider");
    fight(game, players, {giant}, {{bear, giant}, {banded, giant}, {spider, giant}});
    EXPECT_NE(dealDamage(players[0]), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the defending player divides the banded attacker's 6 damage";
    EXPECT_EQ(pending->responderId, 1);
    EXPECT_EQ(pending->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(pending->spec.total, 6);
    ASSERT_EQ(pending->spec.options.size(), 3); // three blockers: 28 splits, no list and no cap
    // A total other than the power is refused and the question stays open.
    EXPECT_EQ(answerDivide(game, players[1], {2, 2, 1}), Response::RespContextError);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(spider->getDamage(), 0);
    ASSERT_EQ(answerDivide(game, players[1], {2, 2, 2}), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bear->getDamage(), 0); // dead, so the marked damage is gone
    EXPECT_EQ(banded->getDamage(), 0);
    EXPECT_EQ(spider->getDamage(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1); // only the 1/3 spider survives
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 2); // the 2/2 bear and banding soldier died
    EXPECT_EQ(giant->getDamage(), 2 + 2 + 1); // the blockers still deal their damage to the attacker
}

TEST_F(BandingP2Test, ATramplerBlockedByABandingCreatureStaysByHand)
{
    startGame();
    Server_Card *trampler = put(players[0], "Test Wild Trampler");
    Server_Card *wall = put(players[1], "Test Banded");
    fight(game, players, {trampler}, {{wall, trampler}});
    EXPECT_EQ(dealDamage(players[0]), Response::RespContextError);
    EXPECT_EQ(wall->getDamage(), 0);
}

TEST_F(BandingP2Test, ABandingTramplerBlockedByANonBandingCreatureTramplesOver)
{
    startGame();
    Server_Card *trampler = put(players[0], "Test Trampler");
    Server_Card *spider = put(players[1], "Test Spider");
    fight(game, players, {trampler}, {{spider, trampler}});
    EXPECT_EQ(dealDamage(players[0]), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "lethal damage to the spider";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Spider");
}

TEST_F(BandingP2Test, UndoingCombatDamageThatKilledABandMemberRestoresTheWholeBand)
{
    startGame();
    Server_Card *a = put(players[0], "Test Banded");
    Server_Card *b = put(players[0], "Test Banded Two");
    Server_Card *bear = put(players[1], "Test Bear");
    fight(game, players, {a, b}, {{bear, a}});
    ASSERT_NE(game->getCombat().findAttack(0, a->getId()), nullptr);
    ASSERT_NE(game->getCombat().findAttack(0, a->getId())->bandId, 0);
    ASSERT_EQ(game->getCombat().findAttack(0, a->getId())->bandId, game->getCombat().findAttack(0, b->getId())->bandId);
    dealDamage(players[0]);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, 0);
    // The blocker's 2 damage kills only b (0 to a, 2 to b).
    ASSERT_EQ(answerDivide(game, players[0], {0, 2}), Response::RespOk);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_UndoResolve undo;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    ASSERT_NE(game->getCombat().findAttack(0, a->getId()), nullptr);
    ASSERT_NE(game->getCombat().findAttack(0, b->getId()), nullptr);
    EXPECT_NE(game->getCombat().findAttack(0, a->getId())->bandId, 0);
    EXPECT_EQ(game->getCombat().findAttack(0, a->getId())->bandId, game->getCombat().findAttack(0, b->getId())->bandId);
}

} // namespace
