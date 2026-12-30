/** @file t8_806_single_card_and_player_reader_words_test.cpp
 *  @brief RemoveCounter Defined$ Opponent: every opponent loses all counters, and undo.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"hexer", "Name:Test Hexer\nManaCost:B B\nTypes:Creature Shaman\nPT:2/1\n"
              "A:AB$ RemoveCounter | Cost$ 0 | CounterType$ All | CounterNum$ All | Defined$ Opponent\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Hexer", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class OpponentCountersTest : public ::testing::Test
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    static Server_Card *putOnBattlefield(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                    Response::RespOk);
                return zone(player, ZoneNames::TABLE)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int playerCounter(const Server_Player *player, const char *name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == QLatin1String(name)) {
                return counter->getCount();
            }
        }
        return 0;
    }

    static void createPlayerCounter(Server_Player *player, const QString &name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name.toStdString());
        cmd.set_radius(20);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
    }
};

} // namespace

// `Defined$ Opponent` takes every counter off each opponent (Final Act), leaves the caster's, and undoes.
TEST_F(OpponentCountersTest, DefinedOpponentRemovesEveryOpponentsCounters)
{
    startGame();
    Server_Card *hexer = putOnBattlefield(players[0], "Test Hexer");
    createPlayerCounter(players[0], QStringLiteral("energy"), 4);
    createPlayerCounter(players[1], QStringLiteral("energy"), 2);
    createPlayerCounter(players[2], QStringLiteral("experience"), 3);

    Command_ActivateAbility activate;
    activate.set_card_id(hexer->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();

    Command_ResolveCard resolve;
    resolve.set_card_id(ability->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(playerCounter(players[0], "energy"), 4);
    EXPECT_EQ(playerCounter(players[1], "energy"), 0);
    EXPECT_EQ(playerCounter(players[2], "experience"), 0);

    Command_UndoResolve undo;
    GameEventStorage undone;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undone), Response::RespOk);
    EXPECT_EQ(playerCounter(players[1], "energy"), 2);
    EXPECT_EQ(playerCounter(players[2], "experience"), 3);
}
