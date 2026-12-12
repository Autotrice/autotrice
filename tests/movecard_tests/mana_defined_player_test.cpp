/** @file mana_defined_player_test.cpp
 *  @brief MANA-DEFINED-PLAYER: `Defined$` on a Mana link names who gets the mana; undo takes it back from each. Made-up
 * cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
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
    {"gift", "Name:Test Gift\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ R | Amount$ 2 | Defined$ Opponent\n"},
    {"boon", "Name:Test Boon\nManaCost:G\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
             "A:AB$ PutCounter | Cost$ 1 | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBMana\n"
             "SVar:DBMana:DB$ Mana | Produced$ B | Amount$ 2 | Defined$ EnchantedController\n"},
    {"both", "Name:Test Both\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ G | Defined$ Player\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gift", "Test Both", "Test Boon"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaDefinedPlayerTest : public ::testing::Test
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }
};

TEST_F(ManaDefinedPlayerTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ Opponent")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ Player")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ EnchantedController")),
              QStringList{});
    // The Mana check has no trigger scope, so trigger-scoped forms stay manual instead of being claimed.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ TriggeredPlayer")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ TriggeredCardController")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ Self")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Defined$ Bogus")).isEmpty());
}

TEST_F(ManaDefinedPlayerTest, OpponentsGetTheManaAndUndoTakesItBack)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Gift", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_EQ(pool(players[1], "r"), 2);
    EXPECT_EQ(pool(players[2], "r"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[1], "r"), 0);
    EXPECT_EQ(pool(players[2], "r"), 0);
}

TEST_F(ManaDefinedPlayerTest, EveryPlayerGetsItAndUndoRefusesWhenSpent)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Both", ZoneNames::STACK)), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(pool(players[i], "g"), 1) << i;
    }
    for (Server_Counter *c : players[1]->getCounters()) {
        if (c->getName() == QLatin1String("g")) {
            EXPECT_TRUE(c->setCount(0)); // spent
        }
    }
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(ManaDefinedPlayerTest, EnchantedControllerGetsTheMana)
{
    // The source permanent must reach the player resolver: an Aura on the opponent's creature pays that creature's
    // controller, not nobody.
    startGame();
    Server_Card *host = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *boon = put(players[0], "Test Boon", ZoneNames::TABLE);
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(boon->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(host->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdAttachCard(attach, rc, ges), Response::RespOk);
    ASSERT_EQ(boon->getParentCard(), host);

    Command_ActivateAbility act;
    act.set_card_id(boon->getId());
    act.set_ability_index(0);
    act.set_pay_cost(false);
    GameEventStorage actGes;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, actGes), Response::RespOk);
    const QList<Server_Card *> stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    ASSERT_EQ(resolve(players[0], stack.last()), Response::RespOk);
    EXPECT_EQ(pool(players[1], "b"), 2);
    EXPECT_EQ(pool(players[0], "b"), 0);
}

} // namespace
