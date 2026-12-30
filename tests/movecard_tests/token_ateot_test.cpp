/** @file token_ateot_test.cpp
 *  @brief TOKEN-ATEOT: Token links with AtEOT$ (exile or sacrifice at the next end step) and RememberTokens$ (counters
 *         on the new token), with undo and automation off.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <QFile>
#include <QProcessEnvironment>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

// The RNG hook is the engine's global one (libcockatrice_rng): RNG_Abstract *rng = nullptr; is pointed at the
// fixed LowestRng below in the fixture's SetUp.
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
    {"feral", "Name:Test Sorcery Alpha\nManaCost:3 R R R\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 3 | TokenScript$ "
              "r_3_1_elemental_haste | AtEOT$ Exile\n"},
    {"angelic",
     "Name:Test Instant Bravo\nManaCost:3 W W\nTypes:Instant\nA:SP$ Token | TokenScript$ w_4_4_angel_flying | "
     "AtEOT$ Sacrifice\n"},
    {"body", "Name:Test Sorcery Charlie\nManaCost:G G G U U U\nTypes:Sorcery\n"
             "A:SP$ Token | TokenScript$ gu_0_0_fractal | RememberTokens$ True | SubAbility$ DBCounters\n"
             "SVar:DBCounters:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 3 | SubAbility$ "
             "DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // TOKEN-MEMORY: a delayed trigger reads the token an earlier link remembered; the resolve pauses after the
    // Token link so the trigger is planned on the real token.
    {"token delay",
     "Name:Test Token Delay\nManaCost:1 G\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ gu_0_0_fractal | RememberTokens$ True | SubAbility$ Delay\n"
     "SVar:Delay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | RememberObjects$ Remembered "
     "| Execute$ Kill | TriggerDescription$ At the beginning of the next end step, exile that token.\n"
     "SVar:Kill:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | Origin$ Battlefield | Destination$ "
     "Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Sorcery Alpha", "Test Instant Bravo", "Test Sorcery Charlie", "Test Token Delay"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Island", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TokenAteotTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript("r_3_1_elemental_haste", "Name:Elemental Token\nManaCost:no cost\nTypes:Creature Elemental\nPT:3/1\nColors:red\nK:Haste\n");
        server.library.addTokenScript("w_4_4_angel_flying", "Name:Angel Token\nManaCost:no cost\nTypes:Creature Angel\nPT:4/4\nColors:white\nK:Flying\n");
        server.library.addTokenScript("gu_0_0_fractal", "Name:Fractal Token\nManaCost:no cost\nTypes:Creature Fractal\nPT:0/0\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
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

    bool automate = true;
    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    static int tokenCount(Server_Player *player, const char *script = "r_3_1_elemental_haste")
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String(script) ? 1 : 0;
        }
        return n;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(spell->getZone()->getName().toStdString());
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Server_Card *only(Server_Player *player)
    {
        const QList<Server_Card *> cards = player->getZones().value(ZoneNames::TABLE)->getCards();
        return cards.isEmpty() ? nullptr : cards.last();
    }
};

} // namespace

TEST_F(TokenAteotTest, FeralLightningExilesItsTokensAtTheNextEndStep)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 3);
    EXPECT_EQ(game->getEndStepDuties().size(), 3);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(TokenAteotTest, AngelicFavorSacrificesItsToken)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "w_4_4_angel_flying"), 1);
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0], "w_4_4_angel_flying"), 0);
}

TEST_F(TokenAteotTest, UndoTakesTheDutyBackWithTheTokens)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10); // nothing to do, and no crash
}

TEST_F(TokenAteotTest, ATokenThatLeftIsLeftAlone)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_Card *token = only(players[0]);
    CardToMove move;
    move.set_card_id(token->getId());
    GameEventStorage ges;
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::HAND), 0, 0),
              Response::RespOk);
    game->setActivePhase(10);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(TokenAteotTest, RememberedTokenGetsTheCounters)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Sorcery Charlie", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_Card *token = only(players[0]);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getCounter(token->counterIdForType("+1/+1")), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "gu_0_0_fractal"), 0);
}

TEST_F(TokenAteotTest, ADelayedTriggerReadsTheRememberedToken)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Token Delay", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0], "gu_0_0_fractal"), 1);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(game->getEffectStatics().first().remembered.size(), 1) << "the delayed trigger carries the token";
    game->setActivePhase(10);
    Server_Card *offer = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offer = card;
        }
    }
    ASSERT_NE(offer, nullptr);
    ASSERT_EQ(resolve(players[0], offer), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "gu_0_0_fractal"), 0) << "the delayed trigger exiled the token";
}

TEST_F(TokenAteotTest, UndoOfThePausedResolveTakesTheTokenAndTheDelayedTrigger)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Token Delay", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "gu_0_0_fractal"), 0);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(TokenAteotTest, AutomationOffLeavesEverythingManual)
{
    automate = false;
    startGame();
    Server_Card *spell = put(players[0], "Test Sorcery Alpha", ZoneNames::STACK);
    resolve(players[0], spell);
    EXPECT_EQ(tokenCount(players[0]), 0);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    game->setActivePhase(10);
}

TEST_F(TokenAteotTest, UndoOfTheEndStepMoveBringsTheTokenBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Instant Bravo", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    Server_Card *token = only(players[0]);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(token->getTokenScript(), QString("w_4_4_angel_flying"));
    game->setActivePhase(10);
    EXPECT_EQ(tokenCount(players[0], "w_4_4_angel_flying"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tokenCount(players[0], "w_4_4_angel_flying"), 1);
    EXPECT_EQ(only(players[0])->getPT(), token->getPT());
}
