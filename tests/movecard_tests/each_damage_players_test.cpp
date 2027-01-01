/** @file each_damage_players_test.cpp
 *  @brief EachDamage with player recipients: EachDamage with player recipients
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:1/1\nK:Lifelink\n"},
    {"watcher", "Name:Test Life Watcher\nManaCost:1 W\nTypes:Enchantment\n"
                "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCounter | "
                "TriggerDescription$ Whenever you gain life, put a +1/+1 counter on CARDNAME.\n"
                "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:3\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:5\n"},
    {"doubler", "Name:Test Doubler\nManaCost:2 R\nTypes:Artifact\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Permanent,Player | "
                "ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"giant", "Name:Test Giant\nManaCost:4 W W\nTypes:Creature Giant\nPT:2/9\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | DamageTarget$ Self | "
              "ReplaceWith$ DmgMe | Description$ x\n"
              "SVar:DmgMe:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    {"sanctuary", "Name:Test Sanctuary\nManaCost:5\nTypes:Artifact\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ ExileTop | "
                  "ExecuteMode$ PerTarget | Description$ x\n"
                  "SVar:ExileTop:DB$ Dig | Defined$ ReplacedTarget | DigNum$ X | ChangeNum$ All | "
                  "DestinationZone$ Exile\n"
                  "SVar:X:ReplaceCount$DamageAmount\n"},
    {"stinger", "Name:Test Stinger\nManaCost:1 B\nTypes:Creature Horror\nPT:2/2\nK:Infect\n"},
    {"guard", "Name:Test Guard\nManaCost:W\nTypes:Instant\n"
              "A:SP$ Effect | Name$ Test Guard Shield | ReplacementEffects$ RPrevent\n"
              "SVar:RPrevent:Event$ DamageDone | ValidSource$ Creature | ValidTarget$ You | ReplaceWith$ Gain | "
              "PreventionEffect$ True | Description$ Prevent it.\n"
              "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile\n"
              "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
              "SVar:X:ReplaceCount$DamageAmount\n"},
    {"zap", "Name:Test Zap\nManaCost:1 R\nTypes:Sorcery\n"
            "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Player\n"},
    {"zapwalker", "Name:Test Zap Walker\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | "
                  "ValidTgts$ Planeswalker\n"},
    {"zapmixed", "Name:Test Zap Mixed\nManaCost:1 R\nTypes:Sorcery\n"
                 "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | "
                 "ValidTgts$ Player,Planeswalker\n"},
    {"zapbattle", "Name:Test Zap Battle\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | ValidTgts$ Battle\n"},
    {"burnall", "Name:Test Burn All\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ Count$CardPower | Defined$ Opponent\n"},
    {"selfhit", "Name:Test Self Hit\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | Defined$ You\n"},
    {"zaptarget", "Name:Test Zap Target\nManaCost:1 R\nTypes:Sorcery\n"
                  "A:SP$ EachDamage | ValidTgts$ Creature | ValidCards$ Creature.YouCtrl | NumDmg$ 1 | "
                  "Defined$ Targeted\n"},
    {"duel", "Name:Test Duel\nManaCost:1 G\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBEach\n"
             "SVar:DBEach:DB$ EachDamage | ValidTgts$ Creature.OppCtrl | ToEachOther$ Targeted | "
             "NumDmg$ Count$CardToughness\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Zap", "Test Zap Walker", "Test Zap Battle", "Test Burn All", "Test Self Hit",
                             "Test Duel", "Test Doubler", "Test Zap Target", "Test Zap Mixed", "Test Sanctuary"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Golem", "main");
        deck.addCard("Test Leech", "main");
        deck.addCard("Test Life Watcher", "main");
        deck.addCard("Test Walker", "main");
        deck.addCard("Test Siege", "main");
        deck.addCard("Test Giant", "main");
        deck.addCard("Test Stinger", "main");
        deck.addCard("Test Guard", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EachDamagePlayersTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// A prevention shield of @p amount on @p card.
    void shield(const Server_Card *card, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = card->getZone()->getPlayer()->getPlayerId();
        buff.targetCardId = card->getId();
        buff.preventAmount = amount;
        buff.sourceName = "Test Ward";
        effecthandlers::addBuffsRecordedByCaller(game, {buff});
    }

    /// A prevention shield of @p amount on @p player.
    EndOfTurnBuff playerShield(const Server_Player *player, int amount)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = player->getPlayerId();
        buff.targetCardId = -1;
        buff.preventAmount = amount;
        buff.sourceName = "Test Ward";
        return buff;
    }

    /// Resolves Test Zap (players[0]) at @p victim: each of players[0]'s creatures deals its power to them.
    Response::ResponseCode zap(Server_Player *victim, GameEventStorage &ges);
};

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

Response::ResponseCode EachDamagePlayersTest::zap(Server_Player *victim, GameEventStorage &ges)
{
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    EXPECT_EQ(arrow(players[0], spell, victim), Response::RespOk);
    return resolve(players[0], spell, ges);
}

static int poison(Server_Player *player)
{
    const Server_Counter *counter = player->getCounters().value(player->getPoisonCounterId(), nullptr);
    return counter ? counter->getCount() : 0;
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

TEST_F(EachDamagePlayersTest, TargetedPlayerTakesEachCreaturesPowerAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Bear");
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 - 6);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(EachDamagePlayersTest, DefinedOpponentsAllTakeTheDamage)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36);
    EXPECT_EQ(life(players[2]), 36);
    EXPECT_EQ(life(players[0]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
}

TEST_F(EachDamagePlayersTest, DefinedYouTakesTheDamage)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Golem");
    Server_Card *spell = put(players[0], "Test Self Hit", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 38);
}

TEST_F(EachDamagePlayersTest, LifelinkDamagerGainsTheDamageItDeals)
{
    startGame();
    put(players[0], "Test Leech");
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    EXPECT_EQ(life(players[0]), 41) << "the 1/1 Lifelink Leech gained 1 life";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(EachDamagePlayersTest, EachDamageLifelinkGainsLifeOnceForTheDamageEvent)
{
    startGame();
    put(players[0], "Test Life Watcher");
    put(players[0], "Test Leech");
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 42) << "the Leech dealt 1 to each of two opponents";
    int offered = 0;
    for (const Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            offered += card->getOfferCount();
        }
    }
    EXPECT_EQ(offered, 1) << "one lifelink event offers one LifeGained trigger";
}

TEST_F(EachDamagePlayersTest, TwoTargetedCreaturesDamageEachOtherByToughness)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Golem");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);                                    // the bear's toughness
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1); // the golem's 4 killed the bear
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

// #2454: `Defined$ Targeted` beside `ValidTgts$ Creature` restates the arrow (Case of the Gateway Express): the
// targeted creature is damaged, not refused as "a player".
TEST_F(EachDamagePlayersTest, DefinedTargetedBesideACreatureTargetDamagesThatCreatureAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Zap Target", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    EXPECT_EQ(life(players[1]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getDamage(), 0);
}

static int counterOf(const Server_Card *card, const char *kind)
{
    return card->getCounter(card->counterIdForType(QString::fromLatin1(kind)));
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientLosesLoyaltyAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 2);
    EXPECT_EQ(walker->getDamage(), 0); // loyalty counters, not marked damage
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

// t8-844 (Sarkhan the Mad): "target player or planeswalker" takes the damage whichever of the two was chosen.
TEST_F(EachDamagePlayersTest, PlayerOrPlaneswalkerTargetTakesDamageAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Mixed", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 2);
    EXPECT_EQ(life(players[1]), 40);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
}

TEST_F(EachDamagePlayersTest, PlayerOrPlaneswalkerTargetPlayerLosesLifeAndUndoes)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Mixed", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 36);
    EXPECT_EQ(counterOf(walker, "loyalty"), 6);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(EachDamagePlayersTest, BattleRecipientLosesDefenseAndUndoes)
{
    startGame();
    put(players[0], "Test Golem"); // 4 power
    Server_Card *siege = put(players[1], "Test Siege");
    ASSERT_TRUE(siege->setCounterByType(QStringLiteral("defense"), 5));
    Server_Card *spell = put(players[0], "Test Zap Battle", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, siege), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(siege, "defense"), 1);
    EXPECT_EQ(siege->getDamage(), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(counterOf(siege, "defense"), 5);
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientWithAPreventionShieldTakesWhatTheShieldLeaves)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    shield(walker, 3);
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    // CR 615: the shield stops 3 of the golem's 4 damage; the planner takes the rest off the loyalty.
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 5);
}

TEST_F(EachDamagePlayersTest, PlaneswalkerRecipientWithADamageDoublerTakesDoubleDamage)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[2], "Test Doubler");
    Server_Card *walker = put(players[1], "Test Walker");
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 6));
    Server_Card *spell = put(players[0], "Test Zap Walker", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    // CR 614, 616: the doubler makes the golem's 4 damage 8 (the planeswalker is gone).
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(counterOf(walker, "loyalty"), 0);
}

// #4840: a player takes the damage of a batch through the same steps as a permanent: doubling, shields, redirects.
TEST_F(EachDamagePlayersTest, ADoublerDoublesTheDamageToAPlayerAndLifelinkGainsWhatIsDealt)
{
    startGame();
    put(players[0], "Test Golem"); // 4
    put(players[0], "Test Leech"); // 1, Lifelink
    put(players[2], "Test Doubler");
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 30);
    EXPECT_EQ(life(players[0]), 42) << "the leech dealt 2";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(EachDamagePlayersTest, AShieldOnAPlayerIsUsedUpAcrossTheSources)
{
    startGame();
    put(players[0], "Test Golem"); // 4
    put(players[0], "Test Bear");  // 2
    effecthandlers::addBuffsRecordedByCaller(game, {playerShield(players[1], 5)});
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39) << "5 of the 6 damage is prevented, once";
    EXPECT_EQ(game->buffs().preventShieldOf(players[1]->getPlayerId(), -1), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(game->buffs().preventShieldOf(players[1]->getPlayerId(), -1), 5);
}

TEST_F(EachDamagePlayersTest, AShieldThatGainsLifeGainsWhatItPrevents)
{
    startGame();
    put(players[0], "Test Golem");
    EndOfTurnBuff buff = playerShield(players[1], 3);
    buff.preventGainLifePlayerId = players[1]->getPlayerId();
    effecthandlers::addBuffsRecordedByCaller(game, {buff});
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40 + 3 - 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
}

// CR 615.7: with a lifelinker among the sources, which damage the shield stops matters, and that is a player's choice.
TEST_F(EachDamagePlayersTest, AShieldThatRunsOutBetweenDifferentSourcesIsLeftToThePlayers)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Leech");
    effecthandlers::addBuffsRecordedByCaller(game, {playerShield(players[1], 3)});
    GameEventStorage ges;
    zap(players[1], ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("prevention shield"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(game->buffs().preventShieldOf(players[1]->getPlayerId(), -1), 3);
}

TEST_F(EachDamagePlayersTest, ARedirectSendsThePlayersDamageToThePermanent)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(giant->getDamage(), 6);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(giant->getDamage(), 0);
}

// One shield counter stops a whole event, and the redirected hits are judged one by one: not planned.
TEST_F(EachDamagePlayersTest, ARedirectToAPermanentWithAShieldCounterIsLeftToThePlayers)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    ASSERT_TRUE(giant->setCounterByType(QStringLiteral("shield"), 2));
    GameEventStorage ges;
    zap(players[1], ges);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("redirected"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(giant->getDamage(), 0);
    EXPECT_EQ(counterOf(giant, "shield"), 2);
}

// Only one of the batch's hits goes to the permanent, so its shield counter stops that one.
TEST_F(EachDamagePlayersTest, ARedirectOfOneHitUsesTheShieldCounterOfThePermanent)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *giant = put(players[1], "Test Giant");
    ASSERT_TRUE(giant->setCounterByType(QStringLiteral("shield"), 2));
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 36);
    EXPECT_EQ(giant->getDamage(), 0);
    EXPECT_EQ(counterOf(giant, "shield"), 1);
}

// Doubling changes every hit alike, so it doesn't matter which damage the shield stops.
TEST_F(EachDamagePlayersTest, AShieldThatRunsOutIsUsedBeforeTheDamageIsDoubled)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[0], "Test Bear");
    put(players[2], "Test Doubler");
    effecthandlers::addBuffsRecordedByCaller(game, {playerShield(players[1], 3)});
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 34) << "(4 + 2 - 3) * 2";
}

// "That player exiles that many cards instead": each hit would be planned with the same cards.
TEST_F(EachDamagePlayersTest, ABodyThatTakesCardsReplacesOneHitAndIsRefusedForTwo)
{
    startGame();
    put(players[0], "Test Golem");
    put(players[2], "Test Sanctuary");
    const auto library = [&] { return zone(players[1], ZoneNames::DECK)->getCards().size(); };
    const auto before = library();
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(library(), before - 4);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    ASSERT_EQ(library(), before);

    put(players[0], "Test Bear");
    Server_Card *spell = nullptr;
    for (Server_Card *each : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (each->getName() == QLatin1String("Test Zap")) {
            spell = each;
        }
    }
    ASSERT_NE(spell, nullptr);
    GameEventStorage twoGes;
    resolve(players[0], spell, twoGes);
    EXPECT_TRUE(refusalOf(twoGes).contains(QStringLiteral("several sources"))) << refusalOf(twoGes).toStdString();
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(library(), before);
}

TEST_F(EachDamagePlayersTest, InfectGivesAPlayerPoisonForTheDoubledDamage)
{
    startGame(true);
    put(players[0], "Test Stinger");
    put(players[2], "Test Doubler");
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(poison(players[1]), 4);
    EXPECT_EQ(life(players[1]), before);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(poison(players[1]), 0);
}

TEST_F(EachDamagePlayersTest, NothingIsDealtWhenALaterPlayersHitIsRefused)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *first = put(players[2], "Test Giant");
    Server_Card *second = put(players[2], "Test Giant"); // two redirects: the order is players[2]'s
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(life(players[1]), 40) << "the hit before the refused one isn't dealt either";
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(first->getDamage() + second->getDamage(), 0);
}

TEST_F(EachDamagePlayersTest, APlayerWithoutALifeCounterIsLeftToThePlayers)
{
    startGame();
    put(players[0], "Test Golem");
    // No command takes the life counter away, so it is lifted out of the player's counters for the resolve.
    auto &counters = const_cast<QMap<int, Server_Counter *> &>(players[2]->getCounters());
    Server_Counter *lifeCounter = counters.take(Server_Player::LIFE_COUNTER_ID);
    ASSERT_FALSE(players[2]->hasLifeCounter());
    Server_Card *spell = put(players[0], "Test Burn All", ZoneNames::STACK);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    counters.insert(Server_Player::LIFE_COUNTER_ID, lifeCounter);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("no life counter"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
}

// "The next time a creature would deal damage to you, prevent it": one source's damage, not that of all at once.
TEST_F(EachDamagePlayersTest, AOnceOnlyPreventionStopsOneSourceAndIsRefusedForTwo)
{
    startGame();
    put(players[0], "Test Golem");
    Server_Card *guard = put(players[1], "Test Guard", ZoneNames::STACK);
    GameEventStorage guardGes;
    ASSERT_EQ(resolve(players[1], guard, guardGes), Response::RespOk) << refusalOf(guardGes).toStdString();
    GameEventStorage ges;
    ASSERT_EQ(zap(players[1], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 44) << "4 prevented, 4 gained";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);

    put(players[0], "Test Bear");
    Server_Card *spell = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        spell = card->getName() == QLatin1String("Test Zap") ? card : spell;
    }
    ASSERT_NE(spell, nullptr) << "undo put the spell back";
    GameEventStorage again;
    resolve(players[0], spell, again);
    EXPECT_TRUE(refusalOf(again).contains(QStringLiteral("more than one source"))) << refusalOf(again).toStdString();
    EXPECT_EQ(life(players[1]), 40);
}

} // namespace
