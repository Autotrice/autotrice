/** @file life_totals_replacement_test.cpp
 *  @brief LIFE-TOTALS: SetLife, ExchangeLife and Poison respect life and player-counter replacement effects.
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
    {"setto", "Name:Test SetTo\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | ValidTgts$ Player | LifeAmount$ 25\n"},
    {"poison", "Name:Test Poison\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Poison | ValidTgts$ Player | Num$ 3\n"},
    // Replacement lines the server can't apply, each about one direction and one side of the table.
    {"gainyou", "Name:Test GainYou\nManaCost:2\nTypes:Enchantment\n"
                "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Odd | Description$ x\n"
                "SVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"lossyou", "Name:Test LossYou\nManaCost:2\nTypes:Enchantment\n"
                "R:Event$ LoseLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Odd | Description$ x\n"
                "SVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"gainopp", "Name:Test GainOpp\nManaCost:2\nTypes:Enchantment\n"
                "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ Odd | "
                "Description$ x\nSVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"poisoner", "Name:Test Poisoner\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ValidCounterType$ POISON | "
                 "ReplaceWith$ OnlyOne | Description$ one\n"
                 "SVar:OnlyOne:DB$ ReplaceCounter | ValidCounterType$ POISON | Amount$ 1\n"},
    {"plusone", "Name:Test PlusOne\nManaCost:2 G\nTypes:Enchantment\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ More | Description$ x\n"
                "SVar:More:DB$ ReplaceCounter | ChooseCounter$ True | Amount$ X\nSVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Swap", "Test Pair", "Test SetTo", "Test Poison", "Test GainYou", "Test LossYou",
                             "Test GainOpp", "Test Poisoner", "Test PlusOne"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class LifeTotalsTest : public ::testing::Test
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

    static int poisonOf(const Server_Player *player)
    {
        const Server_Counter *c = player->getCounters().value(player->getPoisonCounterId(), nullptr);
        return c ? c->getCount() : -1;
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


TEST_F(LifeTotalsTest, SetLifeUpIsRefusedWhileAGainReplacementCouldApply)
{
    startGame();
    setLife(30, 12, 40);
    put(players[1], "Test GainYou", ZoneNames::TABLE); // player 1: "if you would gain life"
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(LifeTotalsTest, SetLifeDownIsNotRefusedByAGainReplacement)
{
    startGame();
    setLife(30, 40, 40);
    put(players[1], "Test GainYou", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 25);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(LifeTotalsTest, SetLifeDownIsRefusedWhileALossReplacementCouldApply)
{
    startGame();
    setLife(30, 40, 40);
    put(players[1], "Test LossYou", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(LifeTotalsTest, SetLifeToTheSameTotalIsNeverRefused)
{
    startGame();
    setLife(30, 25, 40);
    put(players[1], "Test GainYou", ZoneNames::TABLE);
    put(players[1], "Test LossYou", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 25);
}

TEST_F(LifeTotalsTest, AReplacementAboutAnotherPlayerDoesNotRefuseSetLife)
{
    startGame();
    setLife(30, 12, 40);
    put(players[2], "Test GainYou", ZoneNames::TABLE); // "you" is player 2, who is not the target
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 25);
}

TEST_F(LifeTotalsTest, AnOpponentGainReplacementRefusesSetLifeUpOnItsOpponents)
{
    startGame();
    setLife(30, 12, 40);
    put(players[2], "Test GainOpp", ZoneNames::TABLE); // opponents of player 2 gain: players 0 and 1
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test SetTo", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(LifeTotalsTest, ExchangeIsRefusedWhenEitherHalfCouldBeReplaced)
{
    startGame();
    setLife(30, 12, 40);
    put(players[0], "Test LossYou", ZoneNames::TABLE); // player 0 would lose 18 in a swap
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(LifeTotalsTest, ExchangeIsRefusedForTheGainingSideToo)
{
    startGame();
    setLife(30, 12, 40);
    put(players[1], "Test GainYou", ZoneNames::TABLE); // player 1 would gain 18
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(LifeTotalsTest, ExchangeWithOnlyUnrelatedReplacementsStillWorksAndUndoes)
{
    startGame();
    setLife(30, 12, 40);
    put(players[2], "Test GainYou", ZoneNames::TABLE);
    put(players[2], "Test LossYou", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Pair", {players[0], players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 12);
    EXPECT_EQ(life(players[1]), 30);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 30);
    EXPECT_EQ(life(players[1]), 12);
}

TEST_F(LifeTotalsTest, ExchangeOfEqualTotalsIsNeverRefused)
{
    startGame();
    setLife(20, 20, 20);
    put(players[0], "Test GainYou", ZoneNames::TABLE);
    put(players[0], "Test LossYou", ZoneNames::TABLE);
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Swap", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 20);
}

TEST_F(LifeTotalsTest, PoisonCountersGoThroughAPlayerCounterReplacement)
{
    commanderRules = true; // the poison counter comes with Commander rules
    startGame();
    put(players[1], "Test PlusOne", ZoneNames::TABLE); // "if you would get counters, you get that many plus one"
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Poison", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(poisonOf(players[1]), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(LifeTotalsTest, PoisonIsRefusedWhileAnUnreadableCounterReplacementIsInPlay)
{
    commanderRules = true;
    startGame();
    put(players[1], "Test Poisoner", ZoneNames::TABLE); // a line the server can't apply
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Poison", {players[1]});
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Poisoner")) << refusalOf(ges).toStdString();
    EXPECT_EQ(poisonOf(players[1]), 0);
}

TEST_F(LifeTotalsTest, PoisonOnAPlayerTheReplacementIsNotAboutIsUnchanged)
{
    commanderRules = true; // the poison counter comes with Commander rules
    startGame();
    put(players[2], "Test PlusOne", ZoneNames::TABLE);
    put(players[2], "Test Poisoner", ZoneNames::TABLE); // not applied by the server, but about players[2] only
    GameEventStorage ges;
    Server_Card *spell = cast(players[0], "Test Poison", {players[1]});
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(poisonOf(players[1]), 3) << poisonOf(players[0]) << poisonOf(players[2]);
}
