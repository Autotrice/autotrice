/** @file life_gain_replace_test.cpp
 *  @brief LIFE-GAIN-REPLACE: "plus N" and "twice" life gain replacements apply to GainLife, lifelink, SetLife,
 * ExchangeLife and an alternative cost, in the order that gives the most life, and undo takes back what really came.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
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
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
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
    {"plus1",
     "Name:Test PlusOne\nManaCost:2 W\nTypes:Enchantment\n"
     "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ More | Description$ x\n"
     "SVar:More:DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ X\nSVar:X:ReplaceCount$LifeGained/Plus.1\n"},
    {"twice", "Name:Test Twice\nManaCost:2 W\nTypes:Enchantment\n"
              "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Dbl | Description$ x\n"
              "SVar:Dbl:DB$ ReplaceEffect | VarName$ LifeGained | VarValue$ X\nSVar:X:ReplaceCount$LifeGained/Twice\n"},
    {"gaindraw", "Name:Test GainDraw\nManaCost:2\nTypes:Enchantment\n"
                 "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Odd | Description$ x\n"
                 "SVar:Odd:DB$ Draw | NumCards$ 1\n"},
    {"owngate", "Name:Test OwnGate\nManaCost:2\nTypes:Artifact\nS:Mode$ CantGainLife | ValidPlayer$ You\n"},
    {"gain3", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"gain0", "Name:Test Gain Zero\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 0\n"},
    {"give3",
     "Name:Test Give Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | ValidTgts$ Opponent | LifeAmount$ 3\n"},
    {"lose3", "Name:Test Lose Three\nManaCost:1 B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ You | LifeAmount$ 3\n"},
    {"set50", "Name:Test Set Fifty\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 50\n"},
    {"set40", "Name:Test Set Forty\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 40\n"},
    {"swap", "Name:Test Swap\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ExchangeLife | ValidTgts$ Opponent\n"},
    {"payalt", "Name:Test Pay Alt\nManaCost:2 G\nTypes:Instant\n"
               "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ PayLife<3>\n"
               "A:SP$ Draw | NumCards$ 1\n"},
    {"givealt", "Name:Test Give Alt\nManaCost:2 G\nTypes:Instant\n"
                "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ All | Cost$ GainLife<3/Player.Opponent>\n"
                "A:SP$ Draw | NumCards$ 1\n"},
    {"vampire", "Name:Test Vampire\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/3\nK:Lifelink\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test PlusOne", "Test Twice", "Test GainDraw", "Test OwnGate", "Test Gain Three",
                             "Test Gain Zero", "Test Give Three", "Test Lose Three", "Test Set Fifty", "Test Set Forty",
                             "Test Swap", "Test Pay Alt", "Test Give Alt", "Test Vampire"}) {
        for (int i = 0; i < 3; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class LifeGainReplaceTest : public ::testing::Test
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

    static bool hasNotice(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }

    /// Puts @p name on the stack for @p caster and aims an arrow at each of @p targets.
    Server_Card *cast(Server_Player *caster, const char *name, std::initializer_list<Server_Player *> targets = {})
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        for (Server_Player *t : targets) {
            EXPECT_EQ(arrow(caster, spell, t), Response::RespOk);
        }
        return spell;
    }

    void table(Server_Player *player, const char *name, int copies = 1)
    {
        for (int i = 0; i < copies; ++i) {
            put(player, name, ZoneNames::TABLE);
        }
    }

    Response::ResponseCode run(Server_Player *caster,
                               const char *name,
                               GameEventStorage &ges,
                               std::initializer_list<Server_Player *> targets = {})
    {
        return resolve(caster, cast(caster, name, targets), ges);
    }

    void setLife(int a, int b, int c)
    {
        GameEventStorage ges;
        players[0]->changeLife(a - life(players[0]), ges);
        players[1]->changeLife(b - life(players[1]), ges);
        players[2]->changeLife(c - life(players[2]), ges);
    }

    /// Player 0 attacks player 1 with a lifelink 2/3 and combat damage is dealt; returns the notices.
    void lifelinkHit(GameEventStorage &ges)
    {
        Server_Card *vampire = put(players[0], "Test Vampire", ZoneNames::TABLE);
        vampire->setPT("2/3");
        game->setActivePhase(5);
        {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(vampire->getId());
            cmd.set_defender_player_id(1);
            cmd.set_defender_card_id(-1);
            ResponseContainer rc(0);
            GameEventStorage g;
            ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, g), Response::RespOk);
        }
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::ATTACKERS);
            ResponseContainer rc(0);
            GameEventStorage g;
            ASSERT_EQ(players[0]->cmdConfirmCombat(cmd, rc, g), Response::RespOk);
        }
        game->setActivePhase(6);
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::BLOCKERS);
            ResponseContainer rc(0);
            GameEventStorage g;
            ASSERT_EQ(players[1]->cmdConfirmCombat(cmd, rc, g), Response::RespOk);
        }
        Command_DealCombatDamage cmd;
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell->getId());
        cmd.set_alt_cost(true);
        ResponseContainer rc(0);
        return player->cmdPayCost(cmd, rc, ges);
    }

    Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }
};

TEST_F(LifeGainReplaceTest, PlusThenDoubleTakesTheBiggerOrder)
{
    startGame();
    table(players[0], "Test PlusOne");
    table(players[0], "Test Twice");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 48); // (3 + 1) * 2, not 3 * 2 + 1
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(LifeGainReplaceTest, TwoDoublersMakeFour)
{
    startGame();
    table(players[0], "Test Twice", 2);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 52); // 3 * 4
}

TEST_F(LifeGainReplaceTest, PlusAloneAndDoublerAloneAndSeveral)
{
    startGame();
    table(players[0], "Test PlusOne", 2);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 45); // 3 + 1 + 1
}

TEST_F(LifeGainReplaceTest, LifelinkIsReplaced)
{
    startGame();
    table(players[0], "Test PlusOne");
    table(players[0], "Test Twice");
    GameEventStorage ges;
    lifelinkHit(ges);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[0]), 46); // (2 + 1) * 2
}

TEST_F(LifeGainReplaceTest, LifelinkWithUnreadableReplacerKeepsAmountAndSaysSo)
{
    startGame();
    table(players[0], "Test Twice");
    table(players[0], "Test GainDraw");
    GameEventStorage ges;
    lifelinkHit(ges);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[0]), 42); // left as dealt, nothing guessed
    EXPECT_TRUE(hasNotice(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED));
}

TEST_F(LifeGainReplaceTest, SetLifeUpwardsIsReplaced)
{
    startGame();
    table(players[0], "Test Twice");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Set Fifty", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 60); // gains 10, twice that much (CR 119.5)
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LifeGainReplaceTest, ExchangeLifeUpwardsIsReplaced)
{
    startGame();
    table(players[0], "Test Twice");
    setLife(10, 30, 40);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Swap", ges, {players[1]}), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 50); // gains 20, twice that much
    EXPECT_EQ(life(players[1]), 10); // a loss is not replaced
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 10);
    EXPECT_EQ(life(players[1]), 30);
}

TEST_F(LifeGainReplaceTest, LosingOrPayingLifeUntouched)
{
    startGame();
    table(players[0], "Test Twice");
    table(players[0], "Test PlusOne");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Lose Three", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 37);
    Server_Card *spell = put(players[0], "Test Pay Alt", ZoneNames::STACK);
    EXPECT_EQ(pay(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 34);
}

TEST_F(LifeGainReplaceTest, ZeroGainAndCantGainLockStayZero)
{
    startGame();
    table(players[0], "Test PlusOne");
    table(players[0], "Test Twice");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Set Forty", ges), Response::RespOk); // the same total: no gain
    EXPECT_EQ(life(players[0]), 40);
    run(players[0], "Test Gain Zero", ges);
    EXPECT_EQ(life(players[0]), 40);
    table(players[0], "Test OwnGate");
    GameEventStorage again;
    run(players[0], "Test Gain Three", again);
    EXPECT_EQ(life(players[0]), 40); // CR 119.7: the lock stops the gain, nothing is added to it
}

TEST_F(LifeGainReplaceTest, OpponentsGainUntouched)
{
    startGame();
    table(players[0], "Test Twice");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Give Three", ges, {players[1]}), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 43); // the line is about its holder only
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LifeGainReplaceTest, UnsupportedGainLifeStillRefuses)
{
    startGame();
    table(players[0], "Test Twice");
    table(players[0], "Test GainDraw");
    GameEventStorage ges;
    EXPECT_EQ(run(players[0], "Test Gain Three", ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LifeGainReplaceTest, UndoTakesBackFullReplacedGain)
{
    startGame();
    table(players[0], "Test Twice");
    table(players[0], "Test PlusOne");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 48);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LifeGainReplaceTest, AltCostOpponentGainUndoExact)
{
    startGame();
    table(players[1], "Test Twice");   // the opponent who gains doubles it
    table(players[2], "Test OwnGate"); // the third player can't gain, so there is one opponent to ask for
    Server_Card *spell = put(players[0], "Test Give Alt", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(pay(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), 46);
    EXPECT_EQ(life(players[2]), 40);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(LifeGainReplaceTest, UndoOfLostLifeIsExactWithADoublerOut)
{
    startGame();
    table(players[0], "Test Twice");
    GameEventStorage lost;
    ASSERT_EQ(run(players[0], "Test Lose Three", lost), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(LifeGainReplaceTest, UndoOfPaidLifeIsExactWithADoublerOut)
{
    startGame();
    table(players[0], "Test Twice");
    Server_Card *spell = put(players[0], "Test Pay Alt", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(pay(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 37);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40); // the refund is not a gain: nothing doubled
}

TEST_F(LifeGainReplaceTest, AnotherPlayersDoublerDoesNotTouchYourGain)
{
    startGame();
    table(players[2], "Test Twice");
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}
