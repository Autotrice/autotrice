/** @file divided_computed_total_test.cpp
 *  @brief A computed DividedAsYouChoose$ total (`X`, a count) on DealDamage and PutCounter: the support check
 *         and the resolver agree, X=3 over two targets is split by prompt, X=0 or too few for the targets is refused.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kScripts[][2] = {
    {"xdmg", "Name:Test X Dmg\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMin$ 1 | TargetMax$ 3 | NumDmg$ X | DividedAsYouChoose$ X\nSVar:X:Number$3\n"},
    {"zerodmg", "Name:Test Zero Dmg\nManaCost:2 R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | TargetMin$ 1 | TargetMax$ 3 | NumDmg$ X | DividedAsYouChoose$ X\nSVar:X:Number$0\n"},
    {"xcounter", "Name:Test X Counter\nManaCost:2 G\nTypes:Instant\nA:SP$ PutCounter | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 3 | CounterType$ P1P1 | CounterNum$ X | DividedAsYouChoose$ X\nSVar:X:Number$3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test X Dmg", "Test Zero Dmg", "Test X Counter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DividedTotalTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static int count(Server_Player *player, const char *zone, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode divide(Server_Player *player, unsigned promptId, std::initializer_list<int> amounts)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (int a : amounts) {
            cmd.add_amount(a);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static int counters(const Server_Card *card)
    {
        int n = 0;
        for (const int each : card->getCounters()) {
            n += each;
        }
        return n;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(DividedTotalTest, DamageXOverTwoTargetsAsksThenSplitsAndUndoes)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test X Dmg", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Divide);
    EXPECT_EQ(game->getPendingResolve()->spec.total, 3);
    EXPECT_EQ(divide(players[0], pendingId(), {1, 2}), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 1);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DividedTotalTest, DamageZeroTotalIsRefusedAndChangesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Zero Dmg", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(DividedTotalTest, CountersXOverTwoTargetsSplits)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[2], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test X Counter", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.total, 3);
    EXPECT_EQ(divide(players[0], pendingId(), {2, 1}), Response::RespOk);
    EXPECT_EQ(counters(bear), 2);
    EXPECT_EQ(counters(golem), 1);
}

TEST_F(DividedTotalTest, SupportCheckAgreesWithTheResolver)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    using rules::TriggerScope;
    const QString dmg = "SP$ DealDamage | ValidTgts$ Any | TargetMax$ 2 | NumDmg$ X | DividedAsYouChoose$ X";
    const QString counter = "SP$ PutCounter | ValidTgts$ Creature | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ X | "
                            "DividedAsYouChoose$ X";
    const QMap<QString, QString> known = {{"X", "Count$Valid Land.YouCtrl"}};
    const QMap<QString, QString> unknown = {{"X", "Count$NoSuchHeadAnywhere"}};
    const QMap<QString, QString> trigger = {{"X", "TriggerCount$Amount"}};
    for (const QString &text : {dmg, counter}) {
        const ScriptAbility ability = ScriptAbility::parse(text);
        EXPECT_EQ(checkAbilityLink(ability, false, &known), QStringList{}) << text.toStdString();
        EXPECT_FALSE(checkAbilityLink(ability, false, &unknown).isEmpty()) << text.toStdString();
        EXPECT_FALSE(checkAbilityLink(ability, false, &trigger).isEmpty()) << text.toStdString();
        TriggerScope scope;
        scope.hasTriggerAmount = true;
        EXPECT_EQ(checkAbilityLink(ability, false, &trigger, scope), QStringList{}) << text.toStdString();
        EXPECT_FALSE(checkAbilityLink(ability, false, nullptr).isEmpty()) << text.toStdString();
    }
    const QString literal = "SP$ DealDamage | ValidTgts$ Any | TargetMax$ 2 | NumDmg$ 4 | DividedAsYouChoose$ 4";
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(literal)), QStringList{});
    // Still refused without targets, whatever the total.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("SP$ DealDamage | Defined$ You | NumDmg$ X | DividedAsYouChoose$ X"),
                                 false, &known)
                    .contains("param:DealDamage.DividedAsYouChoose"));
}

} // namespace
