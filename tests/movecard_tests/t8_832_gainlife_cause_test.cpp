/** @file t8_832_gainlife_cause_test.cpp
 *  @brief GainLife replacement with a LoseLife body and `ValidSource$ SpellAbility` (Rain of Gore): a gain a spell
 *         or ability causes its controller to gain becomes a loss. Uses made-up scripts only.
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
#include "game/server_mutators.h"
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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
    {"rain", "Name:Test Rain\nManaCost:2 B\nTypes:Enchantment\n"
             "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ Player | ValidSource$ SpellAbility | "
             "SourceController$ True | ReplaceWith$ RLose | Description$ x\n"
             "SVar:RLose:DB$ LoseLife | LifeAmount$ X | Defined$ ReplacedPlayer\nSVar:X:ReplaceCount$LifeGained\n"},
    {"lich", "Name:Test Lich\nManaCost:B B B B\nTypes:Enchantment\n"
             "R:Event$ GainLife | ActiveZones$ Battlefield | ValidPlayer$ You | AILogic$ LichDraw | ReplaceWith$ Draw\n"
             "SVar:Draw:DB$ Draw | Defined$ You | NumCards$ Y\nSVar:Y:ReplaceCount$LifeGained\n"},
    {"gain3", "Name:Test Gain Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"give3",
     "Name:Test Give Three\nManaCost:1 W\nTypes:Sorcery\nA:SP$ GainLife | ValidTgts$ Opponent | LifeAmount$ 3\n"},
    {"vampire", "Name:Test Vampire\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/3\nK:Lifelink\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rain", "Test Lich", "Test Gain Three", "Test Give Three", "Test Vampire"}) {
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

class RainOfGoreTest : public ::testing::Test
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
};

TEST_F(RainOfGoreTest, YourOwnSpellGainBecomesALoss)
{
    startGame();
    table(players[0], "Test Rain");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), before - 3);
}

TEST_F(RainOfGoreTest, WithoutTheEnchantmentTheGainIsAGain)
{
    startGame();
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 3);
}

TEST_F(RainOfGoreTest, GainGivenToAnOpponentIsNotReplaced)
{
    // "Cause its controller to gain life": the opponent's gain is not the caster's.
    startGame();
    table(players[0], "Test Rain");
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Give Three", ges, {players[1]}), Response::RespOk);
    EXPECT_EQ(life(players[1]), before + 3);
}

TEST_F(RainOfGoreTest, UndoPutsTheLossBack)
{
    startGame();
    table(players[0], "Test Rain");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    ASSERT_EQ(life(players[0]), before - 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(RainOfGoreTest, GainWithNoNamedCauseIsLeftAndSaidSo)
{
    // Lifelink is not a spell or ability the server names a cause for: the amount stays, the gap is shown.
    startGame();
    table(players[0], "Test Rain");
    const int before = life(players[0]);
    GameEventStorage ges;
    mutators::changeLife(players[0], ges, 2);
    EXPECT_EQ(life(players[0]), before + 2);
    EXPECT_TRUE(hasNotice(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED));
}

TEST_F(RainOfGoreTest, LichDrawsTheGainedLifeInsteadOfGainingIt)
{
    startGame();
    table(players[0], "Test Lich");
    const int before = life(players[0]);
    const int hand = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(run(players[0], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), hand + 3);
}

TEST_F(RainOfGoreTest, LichDoesNotChangeAnOpponentsGain)
{
    startGame();
    table(players[0], "Test Lich");
    const int before = life(players[1]);
    const int hand = players[1]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(run(players[1], "Test Gain Three", ges), Response::RespOk);
    EXPECT_EQ(life(players[1]), before + 3);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::HAND)->getCards().size(), hand);
}
