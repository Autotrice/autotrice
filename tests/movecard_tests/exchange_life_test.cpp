/** @file exchange_life_test.cpp
 *  @brief ExchangeLife: target player, two target players, equal totals, life locks (all or nothing), undo.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_life_statics.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QCoreApplication>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"swap", "Name:Test Swap\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ExchangeLife | ValidTgts$ Opponent\n"},
    {"pair", "Name:Test Pair\nManaCost:2 U\nTypes:Sorcery\n"
             "A:SP$ ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2\n"},
    {"close", "Name:Test Close\nManaCost:2 U\nTypes:Sorcery\n"
              "A:SP$ ExchangeLife | ValidTgts$ Player | ConditionCheckSVar$ X | ConditionSVarCompare$ LE5\n"
              "SVar:X:SVar$Y/Abs\nSVar:Y:Count$YourLifeTotal/Minus.Z\nSVar:Z:TargetedPlayer$LifeTotal\n"},
    {"lock", "Name:Test Lock\nManaCost:8\nTypes:Artifact\nS:Mode$ CantChangeLife | ValidPlayer$ You\n"},
    {"nogain", "Name:Test NoGain\nManaCost:2\nTypes:Artifact\nS:Mode$ CantGainLife | ValidPlayer$ Player.Opponent\n"},
    {"nolose", "Name:Test NoLose\nManaCost:2\nTypes:Artifact\nS:Mode$ CantLoseLife | ValidPlayer$ Player.Opponent\n"},
    {"drain", "Name:Test Drain\nManaCost:2\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 7\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"tree", "Name:Test Tree\nManaCost:0\nTypes:Artifact Creature Plant\nPT:0/13\n"
             "A:AB$ ExchangeLifeVariant | Cost$ T | Defined$ You | Mode$ Toughness\n"},
    {"evra", "Name:Test Evra\nManaCost:0\nTypes:Creature Angel\nPT:4/4\n"
             "A:AB$ ExchangeLifeVariant | Cost$ 0 | Defined$ You | Mode$ Power\n"},
    {"perdition", "Name:Test Perdition\nManaCost:0\nTypes:Artifact Creature Tree\nPT:0/13\n"
                  "A:AB$ ExchangeLifeVariant | Cost$ 0 | ValidTgts$ Opponent | Mode$ Toughness\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Swap", "Test Pair", "Test Close", "Test Lock", "Test NoGain", "Test NoLose",
                             "Test Drain", "Test Tree", "Test Evra", "Test Perdition"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class ExchangeLifeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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

    /// Activates ability @p index of @p card; @p spell is the ability waiting on the stack.
    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *card, int index, Server_Card *&spell, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code == Response::RespOk) {
            spell = player->getZones().value(ZoneNames::STACK)->getCards().last();
        }
        return code;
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static int life(const Server_Player *player)
    {
        return player->getLifeTotal();
    }

    /// Puts @p name on the stack for @p caster, aims an arrow at each of @p targets and sets the life totals.
    Server_Card *cast(Server_Player *caster, const char *name, std::initializer_list<Server_Player *> targets)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        for (Server_Player *t : targets) {
            EXPECT_EQ(arrow(caster, spell, t), Response::RespOk);
        }
        return spell;
    }

    void setLife(int a, int b, int c)
    {
        GameEventStorage ges;
        players[0]->changeLife(a - life(players[0]), ges);
        players[1]->changeLife(b - life(players[1]), ges);
        players[2]->changeLife(c - life(players[2]), ges);
    }
};

TEST_F(ExchangeLifeTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const auto link = [&](const char *text) { return checkAbilityLink(ScriptAbility::parse(text), false, nullptr); };
    EXPECT_EQ(link("DB$ ExchangeLife | ValidTgts$ Opponent"), QStringList{});
    EXPECT_EQ(link("DB$ ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2"), QStringList{});
    // Shapes the server can't resolve stay refused.
    EXPECT_FALSE(link("DB$ ExchangeLife | Defined$ You").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLife").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLife | ValidTgts$ Player | TargetMin$ 1 | TargetMax$ 2").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLife | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 3").isEmpty());
    // The remembered numbers are flags the handler fills (REMEMBER-LIFE).
    EXPECT_EQ(link("DB$ ExchangeLife | ValidTgts$ Player | RememberOwnLoss$ True"), QStringList{});
    // The variant exchanges one of the source permanent's stats with a player's life total.
    EXPECT_TRUE(link("DB$ ExchangeLifeVariant | Defined$ You | Mode$ Power").isEmpty());
    EXPECT_TRUE(link("DB$ ExchangeLifeVariant | Defined$ You | Mode$ Toughness").isEmpty());
    EXPECT_TRUE(link("DB$ ExchangeLifeVariant | ValidTgts$ Opponent | Mode$ Toughness").isEmpty());
    // Shapes the server can't run stay refused with their own reason.
    EXPECT_FALSE(link("DB$ ExchangeLifeVariant | Defined$ Opponent | Mode$ Power").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLifeVariant | Defined$ You | Mode$ Life").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLifeVariant | Mode$ Power").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLifeVariant | Defined$ You | ValidTgts$ Opponent | Mode$ Power").isEmpty());
    EXPECT_FALSE(link("DB$ ExchangeLifeVariant | ValidTgts$ Creature | Mode$ Power").isEmpty());
}

TEST_F(ExchangeLifeTest, CasterAndTargetSwapAndUndoRestores)
{
    startGame();
    setLife(30, 12, 40);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 12);
    EXPECT_EQ(life(players[1]), 30);
    EXPECT_EQ(life(players[2]), 40);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(ExchangeLifeTest, TwoTargetPlayersSwapAndUndoRestores)
{
    startGame();
    setLife(30, 12, 5);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Pair", {players[1], players[2]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 5);
    EXPECT_EQ(life(players[2]), 12);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 12);
    EXPECT_EQ(life(players[2]), 5);
}

TEST_F(ExchangeLifeTest, EqualTotalsDoNothing)
{
    startGame();
    setLife(20, 20, 20);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 20);
    EXPECT_EQ(life(players[1]), 20);
}

TEST_F(ExchangeLifeTest, AGainLockStopsTheWholeExchange)
{
    startGame();
    setLife(30, 12, 40);
    put(players[0], "Test NoGain", ZoneNames::TABLE); // opponents of player 0 can't gain
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Player 1 would gain 18: nothing changes for either player.
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(ExchangeLifeTest, AGainLockOnTheOtherSideStillAllowsAPureLoss)
{
    startGame();
    setLife(30, 12, 40);
    put(players[0], "Test NoGain", ZoneNames::TABLE);
    GameEventStorage ges;
    // Player 1 (locked from gaining) would lose 18 and player 0 would gain 18: allowed, the lock only covers player 1.
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    setLife(12, 30, 40);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(ExchangeLifeTest, ALossLockStopsTheWholeExchange)
{
    startGame();
    setLife(30, 12, 40);
    put(players[0], "Test NoLose", ZoneNames::TABLE); // opponents of player 0 can't lose life
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    setLife(12, 30, 40); // player 1 would lose 18
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 12);
    EXPECT_EQ(life(players[1]), 30);
}

TEST_F(ExchangeLifeTest, ACastersLockStopsTheWholeExchange)
{
    startGame();
    setLife(30, 12, 40);
    put(players[0], "Test Lock", ZoneNames::TABLE); // player 0 can neither gain nor lose
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(ExchangeLifeTest, ConditionGateJudgesTheDifference)
{
    startGame();
    setLife(30, 27, 40);
    GameEventStorage ges;
    Server_Card *near = cast(players[0], "Test Close", {players[1]});
    ASSERT_EQ(resolve(players[0], near, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 27);
    EXPECT_EQ(life(players[1]), 30);
}

TEST_F(ExchangeLifeTest, ConditionGateSkipsAWideDifference)
{
    startGame();
    setLife(30, 12, 40);
    GameEventStorage ges2;
    Server_Card *far = cast(players[0], "Test Close", {players[1]});
    ASSERT_EQ(resolve(players[0], far, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(ExchangeLifeTest, ATwoTargetSpellWithOneTargetIsRefused)
{
    startGame();
    setLife(30, 12, 40);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Pair", {players[1]});
    resolve(players[0], spell, ges);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(ExchangeLifeTest, ExchangeLifeVariantSwapsLifeAndToughnessAndUndoRestores)
{
    startGame();
    setLife(20, 12, 40);
    Server_Card *tree = put(players[0], "Test Tree", ZoneNames::TABLE);
    ASSERT_NE(tree, nullptr);
    GameEventStorage ges;
    Server_Card *spell = nullptr;
    ASSERT_EQ(activate(players[0], tree, 0, spell, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[0]), 13);
    EXPECT_EQ(tree->getPT(), QStringLiteral("0/20")); // power untouched, toughness is the old life
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[0]), 20);
    EXPECT_EQ(tree->getPT(), QStringLiteral("0/13"));
}

TEST_F(ExchangeLifeTest, ExchangeLifeVariantSwapsLifeAndPower)
{
    startGame();
    setLife(20, 12, 40);
    Server_Card *angel = put(players[0], "Test Evra", ZoneNames::TABLE);
    ASSERT_NE(angel, nullptr);
    GameEventStorage ges;
    Server_Card *spell = nullptr;
    ASSERT_EQ(activate(players[0], angel, 0, spell, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[0]), 4);
    EXPECT_EQ(angel->getPT(), QStringLiteral("20/4")); // toughness untouched, power is the old life
}

TEST_F(ExchangeLifeTest, ExchangeLifeVariantTargetsAPlayer)
{
    startGame();
    setLife(20, 17, 40);
    Server_Card *tree = put(players[0], "Test Perdition", ZoneNames::TABLE);
    ASSERT_NE(tree, nullptr);
    GameEventStorage ges;
    Server_Card *spell = nullptr;
    ASSERT_EQ(activate(players[0], tree, 0, spell, ges), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[0]), 20);
    EXPECT_EQ(life(players[1]), 13);
    EXPECT_EQ(tree->getPT(), QStringLiteral("0/17"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[1]), 17);
    EXPECT_EQ(tree->getPT(), QStringLiteral("0/13"));
}

TEST_F(ExchangeLifeTest, ExchangeLifeVariantDoesNothingWhenLifeIsLocked)
{
    startGame();
    setLife(20, 12, 40);
    put(players[0], "Test Lock", ZoneNames::TABLE); // player 0 can neither gain nor lose life
    Server_Card *tree = put(players[0], "Test Tree", ZoneNames::TABLE);
    ASSERT_NE(tree, nullptr);
    GameEventStorage ges;
    Server_Card *spell = nullptr;
    ASSERT_EQ(activate(players[0], tree, 0, spell, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(life(players[0]), 20);
    EXPECT_EQ(tree->getPT(), QStringLiteral("0/13"));
}
