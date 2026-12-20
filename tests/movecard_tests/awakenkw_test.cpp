/** @file awakenkw_test.cpp
 *  @brief Awaken keyword: Awaken keyword
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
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
    {"awaken", "Name:Test Awaken\nManaCost:U\nTypes:Sorcery\nK:Awaken:2:1\nA:SP$ Draw | NumCards$ 1\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Awaken", "main");
    deck.addCard("Test Awaken", "main");
    deck.addCard("Test Meadow", "main");
    for (int i = 0; i < 27; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AwakenkwTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QString::fromStdString(notice.reason());
            }
        }
        return {};
    }

    static Server_Counter *poolCounter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = poolCounter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static bool pay(Server_Player *player, const Server_Card *spell, bool awaken)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(awaken);
        ResponseContainer rc(0);
        GameEventStorage ges;
        if (player->cmdPayCost(cmd, rc, ges) != Response::RespOk) {
            return false;
        }
        const auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension());
        return re && re->paid();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    bool isCreature(Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).types.contains(QStringLiteral("Creature"));
    }

    int handSize(Server_Player *player) const
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

TEST_F(AwakenkwTest, AwakenedSpellPutsCountersOnTheLandAndAnimatesIt)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *land = put(p, "Test Meadow");
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    setPool(p, "g", 1);
    ASSERT_TRUE(pay(p, spell, true));
    ASSERT_EQ(arrow(p, spell, land), Response::RespOk);
    const int before = handSize(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(handSize(p), before + 1) << "the spell's own text still happens";
    EXPECT_EQ(plusCounters(land), 2);
    const rules::CardFacts facts = serverrules::factsOf(server.library, land, true);
    EXPECT_TRUE(facts.types.contains("Creature"));
    EXPECT_TRUE(facts.types.contains("Land"));
    EXPECT_TRUE(game->eotKeywordsOf(0, land->getId()).contains("Haste"));
    // permanent: still a creature after the turn passes
    game->setActivePlayer(1);
    EXPECT_TRUE(isCreature(land));
    EXPECT_EQ(plusCounters(land), 2);
}

TEST_F(AwakenkwTest, AwakenCostReplacesTheManaCost)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    ASSERT_TRUE(pay(p, spell, true));
    EXPECT_EQ(poolCounter(p, "u")->getCount(), 1) << "awaken {1} is paid instead of {U}, not on top of it";
    EXPECT_EQ(poolCounter(p, "g")->getCount(), 0);
}

TEST_F(AwakenkwTest, UndoResolveTakesTheAwakeningBack)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *land = put(p, "Test Meadow");
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    setPool(p, "g", 1);
    ASSERT_TRUE(pay(p, spell, true));
    ASSERT_EQ(arrow(p, spell, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    game->recomputeStatics(ges);
    ASSERT_EQ(plusCounters(land), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    game->recomputeStatics(undoGes);
    EXPECT_EQ(plusCounters(land), 0);
    EXPECT_FALSE(isCreature(land));
}

TEST_F(AwakenkwTest, NotAwakenedLeavesTheLandAlone)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *land = put(p, "Test Meadow");
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    setPool(p, "u", 1);
    ASSERT_TRUE(pay(p, spell, false));
    const int before = handSize(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(handSize(p), before + 1);
    EXPECT_EQ(plusCounters(land), 0);
    EXPECT_FALSE(isCreature(land));
}

TEST_F(AwakenkwTest, AwakenedWithoutALandTargetChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    setPool(p, "g", 1);
    ASSERT_TRUE(pay(p, spell, true));
    const int before = handSize(p);
    GameEventStorage ges;
    (void)resolve(p, spell, ges);
    EXPECT_EQ(handSize(p), before) << "a refused resolve changes nothing";
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr);
}

TEST_F(AwakenkwTest, UnknownPaymentStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(3);
    Server_Card *land = put(p, "Test Meadow");
    Server_Card *spell = put(p, "Test Awaken", ZoneNames::STACK);
    ASSERT_NE(land, nullptr);
    GameEventStorage ges;
    (void)resolve(p, spell, ges);
    EXPECT_NE(zone(p, ZoneNames::STACK)->getCard(spell->getId()), nullptr) << "kicked is unknown: nothing automated";
    EXPECT_EQ(plusCounters(land), 0);
}

} // namespace
