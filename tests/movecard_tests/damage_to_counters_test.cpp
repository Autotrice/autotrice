/** @file damage_to_counters_test.cpp
 *  @brief DAMAGE-COUNTERS: "if damage would be dealt to CARDNAME, (prevent it and) put that many +1/+1 or -1/-1 counters
 *         on it instead" (Phytohydra, Phyrexian Hydra shapes) on effect damage.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    {"anybolt", "Name:Test Any Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"testgrowhydra",
     "Name:Test Grow Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:3/3\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
     "PreventionEffect$ True | Description$ x\n"
     "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
     "SVar:X:ReplaceCount$DamageAmount\n"},
    {"testshrinkhydra",
     "Name:Test Shrink Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:3/3\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
     "Description$ x\n"
     "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ M1M1 | CounterNum$ X\n"
     "SVar:X:ReplaceCount$DamageAmount\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    // Lines the server can't apply (the die roll).
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield "
             "| ValidTarget$ You,Creature.YouCtrl | ReplaceWith$ Odd | Description$ x\n"
             "SVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Creature Hydra\nPT:3/3\nR:Event$ DamageDone "
             "| ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Odd | Description$ x\n"
             "SVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"duneward", "Name:Test Duneward\nManaCost:2\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield "
                 "| ValidSource$ Desert | ValidTarget$ Creature.YouCtrl | ReplaceWith$ Odd | Description$ x\n"
                 "SVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Any Bolt", "main");
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Doubler", "main");
        deck.addCard("Test Grow Hydra", "main");
        deck.addCard("Test Shrink Hydra", "main");
        deck.addCard("Test Ward", "main");
        deck.addCard("Test Rock", "main");
        deck.addCard("Test Duneward", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageToCountersTest : public ::testing::Test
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

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace

/// Player 0 bolts (1 damage) the creature @p name that player 1 controls.
class DamageToCounters : public DamageToCountersTest
{
protected:
    Server_Card *boltCreature(const QString &name)
    {
        startGame();
        Server_Card *victim = put(players[1], name, ZoneNames::TABLE);
        Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], bolt, victim), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
        return victim;
    }
    static int counters(const Server_Card *card, const QString &type)
    {
        return card->getCounter(card->counterIdForType(type));
    }
};

TEST_F(DamageToCounters, DamageBecomesPlusCountersAndUndoRestores)
{
    Server_Card *hydra = boltCreature("Test Grow Hydra");
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(hydra, "+1/+1"), 0);
}

TEST_F(DamageToCounters, DamageBecomesMinusCounters)
{
    Server_Card *hydra = boltCreature("Test Shrink Hydra");
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "-1/-1"), 1);
}

TEST_F(DamageToCounters, OrdinaryCreatureStillTakesDamage)
{
    Server_Card *bear = boltCreature("Test Bear");
    EXPECT_EQ(bear->getDamage(), 1);
}

/// Combat damage to a creature whose own line turns damage into counters, then the combat-damage undo.
TEST_F(DamageToCounters, CombatDamageBecomesCountersAndUndoRemovesThem)
{
    startGame();
    put(players[1], "Test Duneward", ZoneNames::TABLE); // only about Deserts, and none is in this combat
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *hydra = put(players[1], "Test Grow Hydra", ZoneNames::TABLE);
    bear->setPT("2/2");
    hydra->setPT("3/3");
    game->setActivePhase(5);
    {
        Command_DeclareAttacker attack;
        attack.set_card_id(bear->getId());
        attack.set_defender_player_id(1);
        attack.set_defender_card_id(-1);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        Command_DeclareBlocker block;
        block.set_card_id(hydra->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(bear->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    }
    {
        ResponseContainer rc(0);
        GameEventStorage dealt;
        Command_DealCombatDamage deal;
        ASSERT_EQ(players[0]->cmdDealCombatDamage(deal, rc, dealt), Response::RespOk) << [&] {
            for (const auto *item : dealt.getGameEventList()) {
                const GameEvent &event = item->getGameEvent();
                if (event.HasExtension(Event_GameLogNotice::ext)) {
                    return event.GetExtension(Event_GameLogNotice::ext).reason();
                }
            }
            return std::string();
        }();
    }
    EXPECT_EQ(hydra->getDamage(), 0);
    EXPECT_EQ(counters(hydra, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(hydra, "+1/+1"), 0);
    EXPECT_EQ(hydra->getDamage(), 0);
}

/// CR 614.5: the counters a damage line puts on the creature pass through counter replacement (doubling).
TEST_F(DamageToCounters, CounterReplacementAppliesToDamageCounters)
{
    startGame();
    put(players[2], "Test Doubler", ZoneNames::TABLE);
    Server_Card *victim = put(players[1], "Test Grow Hydra", ZoneNames::TABLE);
    Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counters(victim, "+1/+1"), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(counters(victim, "+1/+1"), 0);
}

/// #4372: a line the server can't apply stops the damage it may be about, to a player or a creature, and no other.
TEST_F(DamageToCounters, ALineTheServerCantApplyOnlyStopsItsOwnDamage)
{
    const struct
    {
        int player;
        const char *creature; ///< null: the player is hit
        const char *stoppedBy;
    } cases[] = {
        {2, "Test Bear", nullptr}, {2, nullptr, nullptr},         {1, "Test Bear", "Test Ward"},
        {1, nullptr, "Test Ward"}, {2, "Test Rock", "Test Rock"},
    };
    for (const auto &each : cases) {
        SCOPED_TRACE(std::to_string(each.player) + " " + (each.creature ? each.creature : "player"));
        delete game;
        startGame();
        put(players[1], "Test Ward", ZoneNames::TABLE);
        Server_Card *creature = each.creature ? put(players[each.player], each.creature, ZoneNames::TABLE) : nullptr;
        Server_Card *bolt = put(players[0], "Test Any Bolt", ZoneNames::STACK);
        ASSERT_EQ(
            arrow(players[0], bolt, creature ? static_cast<Server_ArrowTarget *>(creature) : players[each.player]),
            Response::RespOk);
        GameEventStorage ges;
        resolve(players[0], bolt, ges);
        if (each.stoppedBy) {
            EXPECT_TRUE(refusalOf(ges).contains(QLatin1String(each.stoppedBy))) << refusalOf(ges).toStdString();
        } else {
            EXPECT_EQ(refusalOf(ges), QString());
        }
        const int dealt = creature ? creature->getDamage() : 40 - life(players[each.player]);
        EXPECT_EQ(dealt, each.stoppedBy ? 0 : 1);
    }
}
