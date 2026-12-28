/** @file unpreventable_effects_test.cpp
 *  @brief the rest of a prevention effect on damage that can't be prevented (CR 615.12, 615.12a): "prevent that
 *         damage and put that many counters" still puts them, "for each 1 damage prevented this way" puts none.
 *         Made-up cards.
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
#include "player_edit_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QSet>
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
    {"torment", "Name:Test Torment\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"venom", "Name:Test Venom\nManaCost:3 G\nTypes:Creature Hydra\nPT:2/2\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
              "PreventionEffect$ True | AlwaysReplace$ True\n"
              "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"twin", "Name:Test Twin Venom\nManaCost:3 G\nTypes:Creature Hydra\nPT:2/2\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
             "PreventionEffect$ True | AlwaysReplace$ True\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
             "PreventionEffect$ True | AlwaysReplace$ True\n"
             "SVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X\n"
             "SVar:X:ReplaceCount$DamageAmount\n"},
    {"capridor", "Name:Test Capridor\nManaCost:3 G\nTypes:Creature Hydra\nPT:2/2\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | "
                 "PreventionEffect$ True\n"
                 "SVar:Counters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                 "SVar:X:ReplaceCount$DamageAmount\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.inZoneBattlefield | "
                "ValidCounterType$ P1P1 | ReplaceWith$ DoubleCounters | Description$ twice\n"
                "SVar:DoubleCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | Amount$ X\n"
                "SVar:X:ReplaceCount$CounterNum/Twice\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"guard", "Name:Test Guard\nManaCost:2 W\nTypes:Creature Human Soldier\nPT:1/4\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature | Prevent$ True\n"},
    {"no_prev_zap", "Name:Test No-Prev Zap\nManaCost:R\nTypes:Instant\n"
                    "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | NoPrevention$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &script : kScripts) {
        const QString name = QString(script[1]).section('\n', 0, 0).mid(5);
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class UnpreventableEffectsTest : public ::testing::Test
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
                QSet<int> before;
                for (const Server_Card *there : to->getCards()) {
                    before.insert(there->getId());
                }
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved->getId())) {
                        return moved;
                    }
                }
                return nullptr;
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

    /// A prevention shield of @p amount on @p card, or on player @p playerId.
    void shield(int playerId, const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = playerId;
        buff.targetCardId = card ? card->getId() : -1;
        buff.preventAmount = amount;
        buff.sourceName = "Test Ward";
        game->addEotBuffs({buff});
    }

    Server_Card *creature(int player, const QString &name, const QString &pt)
    {
        Server_Card *card = put(players[player], name, ZoneNames::TABLE);
        typePt(card, pt);
        return card;
    }

    /// Player 0 casts and resolves @p name, at @p target when given.
    Response::ResponseCode
    cast(const QString &name, Server_ArrowTarget *target = nullptr, GameEventStorage *out = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (target) {
            EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        GameEventStorage local;
        return resolve(players[0], spell, out ? *out : local);
    }

    /// Player 0 attacks player 1 with @p attackers, the first one blocked by @p blocker when given; damage is dealt.
    Response::ResponseCode
    fight(const QList<Server_Card *> &attackers, Server_Card *blocker = nullptr, GameEventStorage *out = nullptr)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_ConfirmCombat confirm;
        game->setActivePhase(5);
        for (Server_Card *attacker : attackers) {
            Command_DeclareAttacker attack;
            attack.set_card_id(attacker->getId());
            attack.set_defender_player_id(1);
            attack.set_defender_card_id(-1);
            EXPECT_EQ(players[0]->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        EXPECT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(6);
        if (blocker) {
            Command_DeclareBlocker block;
            block.set_card_id(blocker->getId());
            block.set_attacker_player_id(0);
            block.set_attacker_card_id(attackers.first()->getId());
            EXPECT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
        }
        confirm.set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(players[1]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        Command_DealCombatDamage deal;
        return players[0]->cmdDealCombatDamage(deal, rc, out ? *out : ges);
    }
};
} // namespace

TEST_F(UnpreventableEffectsTest, SpellThatManyStaysManualWhileDamageCantBePrevented)
{
    // The spell resolver's lethal-damage pass reads the displayed toughness without the planned counters, so a
    // creature the counters would save would die: that form is left to the players there (nothing changes).
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *venom = creature(1, "Test Venom", "2/2");
    EXPECT_NE(cast("Test Zap", venom), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Venom"), 1);
}

TEST_F(UnpreventableEffectsTest, PreventableDamageStillBecomesCountersAlone)
{
    startGame();
    Server_Card *venom = creature(1, "Test Venom", "5/5");
    ASSERT_EQ(cast("Test Zap", venom), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 2);
}

TEST_F(UnpreventableEffectsTest, ForEach1DamagePreventedPutsNoneOnUnpreventableDamage)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *capridor = creature(1, "Test Capridor", "5/5");
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Zap", capridor, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(capridor->getDamage(), 2); // nothing was prevented
    EXPECT_EQ(capridor->getCounter(capridor->counterIdForType("+1/+1")), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(capridor->getDamage(), 0);
}

TEST_F(UnpreventableEffectsTest, ForEach1DamagePreventedStillCountsWhenPreventable)
{
    startGame();
    Server_Card *capridor = creature(1, "Test Capridor", "5/5");
    ASSERT_EQ(cast("Test Zap", capridor), Response::RespOk);
    EXPECT_EQ(capridor->getDamage(), 0);
    EXPECT_EQ(capridor->getCounter(capridor->counterIdForType("+1/+1")), 2);
}

TEST_F(UnpreventableEffectsTest, CombatDamageAndThatManyCountersBoth)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *venom = creature(1, "Test Venom", "5/5");
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, venom, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(venom->getDamage(), 2);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 0);
}

TEST_F(UnpreventableEffectsTest, CombatForEach1DamagePreventedDealsDamageOnly)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *capridor = creature(1, "Test Capridor", "5/5");
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, capridor, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(capridor->getDamage(), 2);
    EXPECT_EQ(capridor->getCounter(capridor->counterIdForType("+1/+1")), 0);
}

TEST_F(UnpreventableEffectsTest, TwoLinesForTheSameDamageCountOnce)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *twin = creature(1, "Test Twin Venom", "5/5");
    GameEventStorage ges;
    ASSERT_EQ(fight({bear}, twin, &ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(twin->getDamage(), 2);
    EXPECT_EQ(twin->getCounter(twin->counterIdForType("+1/+1")), 2);
}

TEST_F(UnpreventableEffectsTest, ACounterDoublerAppliesToTheCounters)
{
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    creature(1, "Test Doubler", "2/2");
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *venom = creature(1, "Test Venom", "5/5");
    ASSERT_EQ(fight({bear}, venom), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 2);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 0);
}

TEST_F(UnpreventableEffectsTest, NoPreventionKeepsTheShield)
{
    // `NoPrevention$ True` on DealDamage: the shield prevents nothing (CR 615.12) and stays whole.
    startGame();
    Server_Card *bear = creature(1, "Test Bear", "5/5");
    shield(1, bear, 3);
    ASSERT_EQ(cast("Test No-Prev Zap", bear), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2);
    EXPECT_EQ(game->preventShieldOf(1, bear->getId()), 3) << "the shield was not used";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(UnpreventableEffectsTest, NoPreventionIgnoresPreventionLines)
{
    startGame();
    put(players[2], "Test Guard", ZoneNames::TABLE);
    Server_Card *bear = creature(1, "Test Bear", "5/5");
    ASSERT_EQ(cast("Test No-Prev Zap", bear), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 2) << "the prevention line does not reduce it";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
    // The same damage without the flag is prevented.
    ASSERT_EQ(cast("Test Zap", bear), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(UnpreventableEffectsTest, NoPreventionStillPutsThatManyCounters)
{
    // "Prevent that damage and put that many counters" still puts them on damage that can't be prevented.
    startGame();
    Server_Card *venom = creature(1, "Test Venom", "5/5");
    ASSERT_EQ(cast("Test No-Prev Zap", venom), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 2);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 2);
}

TEST_F(UnpreventableEffectsTest, CombatThatManyStaysManualWhenTheDamageReachesTheDisplayedToughness)
{
    // The lethal-damage check reads the displayed toughness without the counters (server_card_effects.cpp), so a
    // creature the counters would save is left to the players; nothing changes.
    startGame();
    put(players[2], "Test Torment", ZoneNames::TABLE);
    Server_Card *bear = creature(0, "Test Bear", "2/2");
    Server_Card *venom = creature(1, "Test Venom", "2/2");
    GameEventStorage ges;
    EXPECT_NE(fight({bear}, venom, &ges), Response::RespOk);
    EXPECT_EQ(venom->getDamage(), 0);
    EXPECT_EQ(venom->getCounter(venom->counterIdForType("+1/+1")), 0);
}
