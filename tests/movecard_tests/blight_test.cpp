/** @file amass_protect_test.cpp
 *  @brief Tests for Blight: the support checks, each named player picking their own creature, and undo.
 *         Scripts are made-up cards.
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

#include <iostream>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"blight1", "Name:Test Blight One\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Blight | Num$ 1 | Defined$ You\n"},
    {"blight2opp", "Name:Test Blight Opp\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Blight | Num$ 2 | Defined$ Opponent\n"},
    {"blightx", "Name:Test Blight X\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Blight | Num$ X | Defined$ You\nSVar:X:Number$2/Minus.2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Blight One", "main");
    deck.addCard("Test Blight Opp", "main");
    deck.addCard("Test Blight X", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BlightTest : public ::testing::Test
{
public:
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

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int minus(Server_Card *c)
{
    return c->getCounter(c->counterIdForType("-1/-1"));
}

Server_Card *bear(Server_Player *p)
{
    return BlightTest::put(p, "Test Bear", ZoneNames::TABLE);
}

TEST_F(BlightTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Num$ 1 | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Defined$ Opponent | Num$ 2")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Num$ 1")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Num$ 1 | Defined$ Player")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Num$ 0 | Defined$ You")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Defined$ You")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Blight | Num$ 1 | ValidTgts$ Opponent | Defined$ You")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Blight")), nullptr);
}

TEST_F(BlightTest, OneCreatureNeedsNoPromptAndUndoes)
{
    startGame();
    Server_Card *only = bear(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight One", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(minus(only), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(minus(only), 0);
}

TEST_F(BlightTest, TwoCreaturesAskTheCasterAndAllCountersGoOnOne)
{
    startGame();
    Server_Card *first = bear(players[0]);
    Server_Card *second = bear(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight X", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(minus(first) + minus(second), 0); // X = 0: nothing asked, nothing changes
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    Server_Card *spell = put(players[0], "Test Blight One", ZoneNames::STACK);
    GameEventStorage g2;
    ASSERT_EQ(resolve(players[0], spell, g2), Response::RespOk);
    const Event_PromptRequest req = requestOf(g2);
    ASSERT_EQ(req.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(minus(first), 0);
    EXPECT_EQ(minus(second), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(minus(second), 0);
}

TEST_F(BlightTest, EachOpponentIsAskedThemselvesAndAPlayerWithoutACreatureIsSkipped)
{
    startGame();
    Server_Card *a1 = bear(players[1]);
    Server_Card *a2 = bear(players[1]);
    Server_Card *b1 = bear(players[2]);
    Server_Card *b2 = bear(players[2]);
    Server_Card *mine = bear(players[0]);
    GameEventStorage g1;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight Opp", ZoneNames::STACK), g1), Response::RespOk);
    Event_PromptRequest req = requestOf(g1);
    ASSERT_EQ(req.prompt().options_size(), 2);
    // The question goes to the opponent, not to the caster.
    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], req.prompt().prompt_id(), {0}, wrong), Response::RespOk);
    GameEventStorage g2;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {1}, g2), Response::RespOk);
    req = requestOf(g2);
    ASSERT_EQ(req.prompt().options_size(), 2);
    GameEventStorage g3;
    ASSERT_EQ(answer(players[2], req.prompt().prompt_id(), {0}, g3), Response::RespOk);
    EXPECT_EQ(minus(a1), 0);
    EXPECT_EQ(minus(a2), 2);
    EXPECT_EQ(minus(b1), 2);
    EXPECT_EQ(minus(b2), 0);
    EXPECT_EQ(minus(mine), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(minus(a2), 0);
    EXPECT_EQ(minus(b1), 0);
}

TEST_F(BlightTest, NoCreatureMeansNothingHappens)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight One", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
}

} // namespace
