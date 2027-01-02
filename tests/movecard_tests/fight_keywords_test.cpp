/** @file fight_keywords_test.cpp
 *  @brief Fight damage from a fighter with Lifelink, Deathtouch, Wither or Infect (printed or granted): life gain,
 *         lethal marking and -1/-1 counters instead of damage, all taken back by one undo. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effects/damage_planner.h"
#include "game/effects/replacement_body.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"duel",
     "Name:Test Duel\nManaCost:1 G\nTypes:Instant\nA:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"ogre", "Name:Test Ogre\nManaCost:3 R R\nTypes:Creature Ogre\nPT:2/4\n"
             "K:CARDNAME can't be destroyed by lethal damage unless lethal damage dealt by a single source is marked "
             "on it.\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Creature Golem\nPT:4/4\n"},
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:2/2\nK:Lifelink\n"},
    {"snake", "Name:Test Snake\nManaCost:1 G\nTypes:Creature Snake\nPT:1/1\nK:Deathtouch\n"},
    {"blight", "Name:Test Blight\nManaCost:1 B\nTypes:Creature Horror\nPT:2/2\nK:Wither\n"},
    {"phyrex", "Name:Test Phyrex\nManaCost:1 B\nTypes:Creature Horror\nPT:1/3\nK:Infect\n"},
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Lifelink\n"},
    {"spark",
     "Name:Test Spark\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
     "| ExcessSVar$ Excess | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"},
    {"sparkany", "Name:Test Spark Any\nManaCost:1 R\nTypes:Sorcery\n"
                 "A:SP$ DealDamage | ValidTgts$ Creature,Planeswalker,Battle | NumDmg$ 7 | ExcessSVar$ Excess "
                 "| SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"},
    {"basilisk", "Name:Test Basilisk\nManaCost:2 G\nTypes:Creature Basilisk\nPT:3/6\nK:Deathtouch\n"},
    {"sourcedspark",
     "Name:Test Sourced Spark\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBDamage\n"
     "SVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 3 | DamageSource$ ParentTarget "
     "| ExcessSVar$ Excess | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Planeswalker Tester\nLoyalty:4\n"},
    {"siege", "Name:Test Siege\nManaCost:3 R\nTypes:Battle Siege\nDefense:5\n"},
    {"spill", "Name:Test Spill\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
              "| ExcessDamage$ TargetedController\n"},
    {"clash", "Name:Test Clash\nManaCost:1 G\nTypes:Sorcery\nA:SP$ Fight | ValidTgts$ Creature | TargetMin$ 2 "
              "| TargetMax$ 2 | ExcessSVar$ Excess | ExcessSVarCondition$ Creature.targetedBy | SubAbility$ DBGain\n"
              "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Excess\n"},
    {"phantom", "Name:Test Phantom\nManaCost:1 W\nTypes:Creature Spirit\nPT:0/0\nK:etbCounter:P1P1:3\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self+counters_GE1_P1P1 "
                "| ReplaceWith$ DBRemoveCounters | PreventionEffect$ True | AlwaysReplace$ True | Description$ If "
                "damage would be dealt to CARDNAME, prevent that damage. Remove a +1/+1 counter from it.\n"
                "SVar:DBRemoveCounters:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"barrage", "Name:Test Barrage\nManaCost:1 R\nTypes:Sorcery\nA:SP$ EachDamage | ValidCards$ Creature.YouCtrl "
                "| NumDmg$ 3 | ValidTgts$ Creature\n"},
    {"trample", "Name:Test Trample\nManaCost:1 G\nTypes:Creature Beast\nPT:5/5\nK:Trample\n"},
    {"stomp", "Name:Test Stomp\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
              "| ExcessDamage$ TargetedController | ExcessDamageCondition$ Card.withTrample\n"},
    {"rampage", "Name:Test Rampage\nManaCost:1 G\nTypes:Sorcery\nA:SP$ TargetOnly | ValidTgts$ Creature.YouCtrl "
                "| SubAbility$ DBDamage\nSVar:DBDamage:DB$ DealDamage | ValidTgts$ Creature.OppCtrl | NumDmg$ 7 "
                "| DamageSource$ ParentTarget | ExcessDamage$ ThisTargetedController "
                "| ExcessDamageCondition$ Card.withTrample\n"},
    {"magnet", "Name:Test Magnet\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
               "| ExcessDamage$ TargetedController | RememberRedirectedExcess$ True | SubAbility$ DBGain\n"
               "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ Count$RememberedNumber\n"},
    {"brancher", "Name:Test Brancher\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
                 "| ExcessSVar$ X | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | "
                 "TrueSubAbility$ DBTrue | FalseSubAbility$ DBFalse\nSVar:DBTrue:DB$ GainLife | Defined$ You | "
                 "LifeAmount$ 5\nSVar:DBFalse:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Brazen Boarding's shape: 4 or more excess conjures a named card, less is read as an amount by the other arm.
    {"boarding",
     "Name:Test Boarding\nManaCost:2 U R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 5 "
     "| ExcessSVar$ X | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | "
     "TrueSubAbility$ Captain | FalseSubAbility$ Crew | BranchConditionSVarCompare$ GE4\n"
     "SVar:Captain:DB$ MakeCard | Name$ Test Leech | Zone$ Battlefield | Conjure$ True\n"
     "SVar:Crew:DB$ GainLife | Defined$ You | LifeAmount$ X\n"},
    // The Branch counts the board the damage changes, not the stored excess. The arm has a gate of its own, so it can't
    // be guarded, and the plan can't pause after damage.
    {"headcount",
     "Name:Test Headcount\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 "
     "| ExcessSVar$ X | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ N | "
     "TrueSubAbility$ DBTrue | BranchConditionSVarCompare$ GE2\nSVar:DBTrue:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 5 | ConditionCheckSVar$ N | ConditionSVarCompare$ GE1\nSVar:N:Count$Valid Creature\n"},
    {"lifecount",
     "Name:Test Lifecount\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 7 | "
     "SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ N | TrueSubAbility$ DBTrue | BranchConditionSVarCompare$ "
     "GE2\nSVar:DBTrue:DB$ GainLife | "
     "Defined$ You | LifeAmount$ 5 | ConditionCheckSVar$ N | ConditionSVarCompare$ GE1\nSVar:N:Count$YourLifeTotal\n"},
    {"killcount",
     "Name:Test Killcount\nManaCost:1 R\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ N | TrueSubAbility$ DBTrue | BranchConditionSVarCompare$ "
     "GE2\nSVar:DBTrue:DB$ GainLife | "
     "Defined$ You | LifeAmount$ 5 | ConditionCheckSVar$ N | ConditionSVarCompare$ GE1\nSVar:N:Count$Valid Creature\n"},
    // Lines the server can't apply to a fight, each about other damage than most fights deal.
    {"ward", "Name:Test Ward\nManaCost:2\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield "
             "| ValidTarget$ You | ReplaceWith$ Odd | Description$ x\nSVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"battleward", "Name:Test Battleward\nManaCost:2\nTypes:Artifact\nR:Event$ DamageDone | ActiveZones$ Battlefield "
                   "| IsCombat$ True | ValidTarget$ Permanent,Player | ReplaceWith$ Odd | Description$ x\n"
                   "SVar:Odd:DB$ RollDice | Sides$ 6\n"},
    {"fury", "Name:Test Fury\nManaCost:2 R\nTypes:Enchantment\nR:Event$ DamageDone | ActiveZones$ Battlefield "
             "| ValidSource$ Card.YouCtrl,Emblem.YouCtrl | ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice "
             "| Description$ x\nSVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
             "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"hydra", "Name:Test Hydra\nManaCost:2 G\nTypes:Creature Hydra\nPT:3/3\nR:Event$ DamageDone "
              "| ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters | PreventionEffect$ True "
              "| Description$ x\nSVar:Counters:DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ P1P1 "
              "| CounterNum$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"brute", "Name:Test Brute\nManaCost:2 R\nTypes:Creature Avatar\nPT:3/3\nS:Mode$ CantPreventDamage | ValidSource$ "
              "Card.Self\n"},
    {"collar", "Name:Test Collar\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:2\n"
               "S:Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddKeyword$ Deathtouch & "
               "Lifelink\n"},
    {"torture", "Name:Test Torture\nManaCost:2 R\nTypes:Artifact\nS:Mode$ CantPreventDamage | Description$ No.\n"},
    {"badlifelink", "Name:Test Bad Lifelink\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Lifelink | Bogus$ 1\n"},
    {"baddeathtouch", "Name:Test Bad Deathtouch\nManaCost:2\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Deathtouch | Bogus$ 1\n"},
    {"badflying", "Name:Test Bad Flying\nManaCost:2\nTypes:Enchantment\n"
                  "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying | Bogus$ 1\n"},
    {"flylifelink", "Name:Test Fly Lifelink\nManaCost:2\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.withFlying | AddKeyword$ Lifelink\n"},
    {"pinger", "Name:Test Pinger\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigDmg | TriggerDescription$ When CARDNAME enters, it deals 1 damage to any target.\n"
               "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"self_remover", "Name:Test Self Remover\nManaCost:3 U\nTypes:Creature Wizard\nPT:2/2\n"
                     "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"serra", "Name:Test Serra\nManaCost:3 W W\nTypes:Creature Angel\nPT:4/4\nK:Flying\nK:Vigilance\n"},
    {"humility", "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | "
                 "RemoveAllAbilities$ True\n"},
    {"march", "Name:Test March\nManaCost:3 U\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Artifact.nonCreature | SetPower$ AffectedX | SetToughness$ AffectedX | "
              "AddType$ Creature\nSVar:AffectedX:Count$CardManaCost\n"},
    {"cant_lifelink_maybe", "Name:Test Cant Lifelink Maybe\nManaCost:2\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature.powerGE3 | CantHaveKeyword$ Lifelink\n"},
    {"cant_lifelink_all", "Name:Test Cant Lifelink All\nManaCost:2\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | Affected$ Creature | CantHaveKeyword$ Lifelink\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:2/2\n"},
    {"remove_flying_maybe", "Name:Test Remove Flying Maybe\nManaCost:2\nTypes:Enchantment\n"
                            "S:Mode$ Continuous | Affected$ Creature.powerGE3 | RemoveKeyword$ Flying\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Duel",
                             "Test Bear",
                             "Test Golem",
                             "Test Leech",
                             "Test Snake",
                             "Test Blight",
                             "Test Phyrex",
                             "Test Banner",
                             "Test Spark",
                             "Test Spill",
                             "Test Clash",
                             "Test Phantom",
                             "Test Barrage",
                             "Test Trample",
                             "Test Stomp",
                             "Test Rampage",
                             "Test Magnet",
                             "Test Brancher",
                             "Test Torture",
                             "Test Brute",
                             "Test Boarding",
                             "Test Headcount",
                             "Test Lifecount",
                             "Test Killcount",
                             "Test Ward",
                             "Test Battleward",
                             "Test Fury",
                             "Test Hydra",
                             "Test Spark Any",
                             "Test Basilisk",
                             "Test Sourced Spark",
                             "Test Walker",
                             "Test Siege",
                             "Test Ogre",
                             "Test Collar",
                             "Test Bad Lifelink",
                             "Test Bad Deathtouch",
                             "Test Bad Flying",
                             "Test Fly Lifelink",
                             "Test Pinger",
                             "Test Self Remover",
                             "Test Serra",
                             "Test Humility",
                             "Test March",
                             "Test Cant Lifelink Maybe",
                             "Test Cant Lifelink All",
                             "Test Clone",
                             "Test Remove Flying Maybe",
                             "Mystery Token"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class FightKeywordsTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static void attach(Server_Player *owner, const Server_Card *equipment, const Server_Card *host)
    {
        Command_AttachCard cmd;
        cmd.set_start_zone(ZoneNames::TABLE);
        cmd.set_card_id(equipment->getId());
        cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(ZoneNames::TABLE);
        cmd.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(owner->cmdAttachCard(cmd, rc, ges), Response::RespOk);
    }

    static int life(Server_Player *player)
    {
        return player->getLifeTotal();
    }

    static int minusCounters(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("M1M1")));
    }

    static int plusCounters(const Server_Card *card)
    {
        return card->getCounter(card->counterIdForType(QStringLiteral("P1P1")));
    }

    static bool onTable(Server_Player *player, const Server_Card *card)
    {
        return zone(player, ZoneNames::TABLE)->getCards().contains(const_cast<Server_Card *>(card));
    }

    /// The controller the turn's damage record names for the damage @p source dealt; -1 without such a record.
    int recordedController(const Server_Card *source)
    {
        for (const rules::TurnDamageEvent &event : game->getTurnHistory()->damageEvents) {
            if (event.source.first == source->getSerial()) {
                return event.sourceControllerId;
            }
        }
        return -1;
    }

    /// Casts Test Duel (players[0]) at @p a and @p b and resolves it.
    Response::ResponseCode duel(Server_Card *a, Server_Card *b, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, a), Response::RespOk);
        EXPECT_EQ(arrow(players[0], spell, b), Response::RespOk);
        return resolve(players[0], spell, ges);
    }

    /// Casts @p name (players[0]) at @p targets and resolves it.
    Response::ResponseCode cast(const QString &name, const QList<Server_Card *> &targets, GameEventStorage &ges)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        for (Server_Card *target : targets) {
            EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        }
        return resolve(players[0], spell, ges);
    }
};

TEST_F(FightKeywordsTest, PrintedLifelinkGainsTheDamageItDealsAndUndoTakesItBack)
{
    startGame();
    Server_Card *leech = put(players[1], "Test Leech");
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(duel(leech, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before + 2); // the leech dealt 2
    EXPECT_EQ(life(players[2]), before);
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_FALSE(onTable(players[1], leech)); // took 4
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(FightKeywordsTest, GrantedLifelinkGainsForTheFightersController)
{
    startGame();
    put(players[1], "Test Banner");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(duel(golem, bear, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before + 2);
    EXPECT_EQ(golem->getDamage(), 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[1]), before);
}

TEST_F(FightKeywordsTest, DeathtouchDamageIsLethalAndUndoBringsItBack)
{
    startGame();
    Server_Card *snake = put(players[1], "Test Snake");
    Server_Card *golem = put(players[2], "Test Golem");
    GameEventStorage ges;
    ASSERT_EQ(duel(snake, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(onTable(players[2], golem)); // 1 deathtouch damage to a 4/4
    EXPECT_FALSE(onTable(players[1], snake));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    // Both creatures come back, as with ordinary lethal fight damage (fight_test checks the same).
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(FightKeywordsTest, WitherPutsMinusCountersInsteadOfDamageAndUndoRemovesThem)
{
    startGame();
    Server_Card *blight = put(players[1], "Test Blight");
    Server_Card *golem = put(players[2], "Test Golem");
    GameEventStorage ges;
    ASSERT_EQ(duel(blight, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(minusCounters(golem), 2);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_FALSE(onTable(players[1], blight)); // the golem's 4 is ordinary damage
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(minusCounters(golem), 0);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightKeywordsTest, InfectPutsMinusCountersOnTheOtherCreature)
{
    startGame();
    Server_Card *phyrex = put(players[1], "Test Phyrex");
    Server_Card *golem = put(players[2], "Test Golem");
    GameEventStorage ges;
    ASSERT_EQ(duel(golem, phyrex, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(minusCounters(golem), 1);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(minusCounters(phyrex), 0);
    EXPECT_FALSE(onTable(players[1], phyrex)); // 4 damage to a 1/3
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(minusCounters(golem), 0);
}

TEST_F(FightKeywordsTest, LifelinkWithUnknownPowerStillRefusesAndChangesNothing)
{
    startGame();
    Server_Card *leech = put(players[1], "Test Leech");
    Server_Card *golem = put(players[2], "Test Golem");
    leech->setPT(QStringLiteral("*/*"));
    const int before = life(players[1]);
    GameEventStorage ges;
    EXPECT_EQ(duel(leech, golem, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("power")) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightKeywordsTest, ExcessDamageIsStoredForLaterLinks)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Spark", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 3); // 7 damage to a 4/4: 3 excess
    EXPECT_FALSE(onTable(players[2], golem));
}

TEST_F(FightKeywordsTest, ExcessDamageIsDealtToTheControllerInstead)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Spill", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), before - 3); // only the 3 past lethal went to the controller
    EXPECT_FALSE(onTable(players[2], golem));
}

TEST_F(FightKeywordsTest, FightExcessIsStoredAndUndoTakesTheLifeBack)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *bear = put(players[2], "Test Bear");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Clash", {golem, bear}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2); // 4 damage to a 2/2: 2 excess
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(FightKeywordsTest, FightExcessAgainstAnOgreEnforcerUsesThePlainLethalAmount)
{
    // Ogre Enforcer changes whether lethal damage destroys it, not how much damage is lethal: excess damage is
    // what is past the toughness left (CR 120.4a, 120.6), and the fight isn't refused.
    startGame();
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *ogre = put(players[2], "Test Ogre");
    ogre->setDamage(4);
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Clash", {golem, ogre}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 4); // 4 damage on a creature with 0 toughness left: all of it is excess
}

TEST_F(FightKeywordsTest, ExcessDamageFromADeathtouchSourceIsEverythingPastOnePoint)
{
    startGame();
    Server_Card *basilisk = put(players[0], "Test Basilisk");
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Sourced Spark", {basilisk, golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2); // 3 deathtouch damage to a 4/4: 1 lethal, 2 excess
    EXPECT_FALSE(onTable(players[2], golem));
    EXPECT_TRUE(onTable(players[0], basilisk));
}

TEST_F(FightKeywordsTest, FightExcessWithDeathtouchIsEverythingPastOnePoint)
{
    startGame();
    Server_Card *basilisk = put(players[1], "Test Basilisk");
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Clash", {golem, basilisk}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 2); // Basilisk's 3 deathtouch damage on a 4/4: 2 excess
    EXPECT_FALSE(onTable(players[2], golem));
    EXPECT_TRUE(onTable(players[1], basilisk)); // it took 4 of its 6 toughness
}

TEST_F(FightKeywordsTest, ExcessDamageToAPlaneswalkerAndBattleUsesLoyaltyAndDefenseLeft)
{
    startGame();
    Server_Card *walker = put(players[2], "Test Walker");
    ASSERT_NE(walker, nullptr);
    ASSERT_TRUE(walker->setCounterByType(QStringLiteral("loyalty"), 4));
    Server_Card *siege = put(players[2], "Test Siege");
    ASSERT_NE(siege, nullptr);
    ASSERT_TRUE(siege->setCounterByType(QStringLiteral("defense"), 5));
    const int before = life(players[0]);
    GameEventStorage g1;
    ASSERT_EQ(cast("Test Spark Any", {walker}, g1), Response::RespOk) << refusalOf(g1).toStdString();
    EXPECT_EQ(life(players[0]), before + 3); // 7 damage to 4 loyalty: 3 excess
    EXPECT_EQ(walker->getCounter(walker->counterIdForType(QStringLiteral("loyalty"))), 0);
    const int middle = life(players[0]);
    GameEventStorage g2;
    ASSERT_EQ(cast("Test Spark Any", {siege}, g2), Response::RespOk) << refusalOf(g2).toStdString();
    EXPECT_EQ(life(players[0]), middle + 2); // 7 damage to 5 defense: 2 excess
    EXPECT_EQ(siege->getCounter(siege->counterIdForType(QStringLiteral("defense"))), 0);
}

TEST_F(FightKeywordsTest, FightIntoAFlameCounterCreatureRemovesACounterAndUndoRestoresIt)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 3);
    ASSERT_EQ(plusCounters(phantom), 3);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Clash", {golem, phantom}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phantom->getDamage(), 0);  // the damage was prevented
    EXPECT_EQ(plusCounters(phantom), 2); // and one counter came off
    EXPECT_TRUE(onTable(players[2], phantom));
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(plusCounters(phantom), 3);
}

TEST_F(FightKeywordsTest, EachDamageIntoAFlameCounterCreatureIsOneDamageEvent)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 3);
    ASSERT_EQ(plusCounters(phantom), 3);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {phantom}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phantom->getDamage(), 0);
    EXPECT_EQ(plusCounters(phantom), 2); // two damagers, one event, one counter
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(plusCounters(phantom), 3);
}

TEST_F(FightKeywordsTest, AShieldCounterPreventsTheDamageOfAFight)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *leech = put(players[2], "Test Leech"); // 2/2, Lifelink
    const auto shields = [&] { return bear->getCounter(bear->counterIdForType(QStringLiteral("shield"))); };
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("shield"), 2));
    const int before = life(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(duel(bear, leech, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(onTable(players[1], bear)) << "2 damage to the 2/2, prevented (CR 122.1c)";
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_EQ(shields(), 1);
    EXPECT_EQ(life(players[2]), before) << "no damage was dealt, so no lifelink";
    EXPECT_FALSE(onTable(players[2], leech)) << "the bear still dealt its 2";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(shields(), 2);
}

TEST_F(FightKeywordsTest, OneShieldCounterPreventsAllOfAnEachDamageEvent)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    const auto shields = [&] { return golem->getCounter(golem->counterIdForType(QStringLiteral("shield"))); };
    ASSERT_TRUE(golem->setCounterByType(QStringLiteral("shield"), 2));
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(onTable(players[2], golem)) << "3 damage twice to the 4/4, all prevented";
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(shields(), 1) << "two damagers, one event, one counter";
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(shields(), 2);
}

TEST_F(FightKeywordsTest, TheLastShieldCounterStopsAllOfAnEachDamageEventAndUndoRestoresIt)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    const auto shields = [&] { return golem->getCounter(golem->counterIdForType(QStringLiteral("shield"))); };
    ASSERT_TRUE(golem->setCounterByType(QStringLiteral("shield"), 1));
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 0) << "both damagers' damage is one event, and one counter prevents it all";
    EXPECT_EQ(shields(), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(shields(), 1);
}

TEST_F(FightKeywordsTest, ExcessRedirectNeedsItsCondition)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Stomp", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), before); // the spell's source has no Trample
}

TEST_F(FightKeywordsTest, ExcessRedirectReadsTheSourceOfTheDamage)
{
    startGame();
    Server_Card *beast = put(players[0], "Test Trample");
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Rampage", {beast, golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), before - 3); // the 5/5 source has Trample: 3 past lethal
}

TEST_F(FightKeywordsTest, RedirectedExcessIsRememberedAsANumber)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int mine = life(players[0]);
    const int theirs = life(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Magnet", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[2]), theirs - 3);
    EXPECT_EQ(life(players[0]), mine + 3); // Count$RememberedNumber read the redirected excess
}

TEST_F(FightKeywordsTest, BranchReadsTheExcessStoredByTheDamageLink)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Brancher", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 5); // 7 damage to a 4/4: 3 excess, so the true arm
}

TEST_F(FightKeywordsTest, EnoughStoredExcessConjuresAndUndoTakesItBack)
{
    startGame();
    Server_Card *snake = put(players[2], "Test Snake");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Boarding", {snake}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // 5 damage to a 1/1: 4 excess, exactly the count the true arm needs.
    const QList<Server_Card *> made = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made.first()->getName(), QStringLiteral("Test Leech"));
    EXPECT_EQ(life(players[0]), before);
    EXPECT_TRUE(zone(players[2], ZoneNames::TABLE)->getCards().isEmpty());
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(FightKeywordsTest, LessStoredExcessTakesTheOtherArmWithTheTrueAmount)
{
    startGame();
    Server_Card *bear = put(players[2], "Test Bear");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Boarding", {bear}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 3); // 5 damage to a 2/2: 3 excess, one short of the true arm
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(FightKeywordsTest, NoStoredExcessTakesTheOtherArmWithZero)
{
    startGame();
    Server_Card *beast = put(players[2], "Test Trample");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Boarding", {beast}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before); // 5 damage to a 5/5: lethal, nothing past it
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_FALSE(onTable(players[2], beast));
}

TEST_F(FightKeywordsTest, StoredExcessCountsTheDamageAlreadyMarked)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage first;
    ASSERT_EQ(duel(put(players[1], "Test Bear"), golem, first), Response::RespOk) << refusalOf(first).toStdString();
    ASSERT_EQ(golem->getDamage(), 2);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Boarding", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 3); // 2 toughness left, 5 damage: 3 excess
}

// CR 704.3, 704.4: state-based actions wait until the spell has resolved, so a creature with lethal damage is still on
// the battlefield when the Branch counts.
TEST_F(FightKeywordsTest, BranchOnTheBoardStillCountsTheCreatureWithLethalDamage)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    put(players[1], "Test Bear");
    const int before = life(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Headcount", {golem}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before + 5); // two creatures: the arm runs
    EXPECT_FALSE(onTable(players[2], golem));
}

// The Destroy leaves one creature of two, so the arm must not run on the count from before it.
TEST_F(FightKeywordsTest, BranchOnTheBoardAfterADestroyIsRefused)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    put(players[1], "Test Bear");
    const int before = life(players[0]);
    GameEventStorage ges;
    cast("Test Killcount", {golem}, ges);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("branch:after-destroy")), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before);
    EXPECT_TRUE(onTable(players[2], golem));
}

// Damage can change a life total (lifelink), and this arm has a condition of its own, so it can't be read late.
TEST_F(FightKeywordsTest, BranchOnALifeTotalAfterTheDamageIsRefused)
{
    startGame();
    Server_Card *golem = put(players[2], "Test Golem");
    const int before = life(players[0]);
    GameEventStorage ges;
    cast("Test Lifecount", {golem}, ges);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("branch:after-dealdamage")), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), before);
    EXPECT_TRUE(onTable(players[2], golem));
    EXPECT_EQ(golem->getDamage(), 0);
}

TEST_F(FightKeywordsTest, UnpreventableFightDamageIsStillDealtToThePhantom)
{
    startGame();
    put(players[2], "Test Torture");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 6);
    phantom->setPT(QStringLiteral("6/6"));
    Server_Card *golem = put(players[1], "Test Golem");
    GameEventStorage ges;
    ASSERT_EQ(duel(golem, phantom, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // CR 615.12: the 4 damage can't be prevented, so it is dealt, and the counter comes off all the same.
    EXPECT_EQ(phantom->getDamage(), 4);
    EXPECT_EQ(plusCounters(phantom), 5);
}

TEST_F(FightKeywordsTest, UnpreventableEachDamageIsStillDealtToThePhantom)
{
    startGame();
    put(players[2], "Test Torture");
    put(players[0], "Test Bear");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 6);
    phantom->setPT(QStringLiteral("6/6"));
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {phantom}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phantom->getDamage(), 3);
    EXPECT_EQ(plusCounters(phantom), 5);
}

// CR 708.2a: a face-down permanent has no abilities, so its keywords are known (none) and it deals plain damage.
TEST_F(FightKeywordsTest, AFaceDownFighterDealsItsDamageWithoutKeywords)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    bear->setFaceDown(true);
    bear->setPT(QStringLiteral("2/2"));
    GameEventStorage ges;
    ASSERT_EQ(duel(bear, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_FALSE(onTable(players[1], bear)) << "the golem dealt 4 to the face-down 2/2";
}

// CR 122.1c: a shield counter is prevention. Damage that can't be prevented goes through it, so the shield stays and
// the "prevent that damage and remove a +1/+1 counter" line is still judged, once for the whole event.
TEST_F(FightKeywordsTest, UnpreventableEachDamageOfSeveralSourcesIgnoresTheShieldCounterAndJudgesTheLine)
{
    startGame();
    put(players[2], "Test Torture");
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 9);
    phantom->setPT(QStringLiteral("9/9"));
    ASSERT_TRUE(phantom->setCounterByType(QStringLiteral("shield"), 1));
    const auto shields = [&] { return phantom->getCounter(phantom->counterIdForType(QStringLiteral("shield"))); };
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {phantom}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phantom->getDamage(), 6);
    EXPECT_EQ(plusCounters(phantom), 8) << "the counter line was judged, one counter for the event";
    EXPECT_EQ(shields(), 1) << "unpreventable damage doesn't use the shield counter";
}

// CR 122.1c, 615.12: in one event the shield counter prevents the hits that can be prevented (once), and the counter
// line still applies to the hits that can't be: that damage is dealt and the counter comes off.
TEST_F(FightKeywordsTest, MixedEachDamageSpendsTheShieldOnThePreventableHitAndJudgesTheLineForTheOther)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Brute");
    Server_Card *phantom = put(players[2], "Test Phantom");
    phantom->setCounter(phantom->counterIdForType(QStringLiteral("P1P1")), 9);
    phantom->setPT(QStringLiteral("9/9"));
    ASSERT_TRUE(phantom->setCounterByType(QStringLiteral("shield"), 1));
    const auto shields = [&] { return phantom->getCounter(phantom->counterIdForType(QStringLiteral("shield"))); };
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Barrage", {phantom}, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(phantom->getDamage(), 3) << "the brute's damage can't be prevented";
    EXPECT_EQ(plusCounters(phantom), 8) << "the counter line applies to it";
    EXPECT_EQ(shields(), 0) << "the bear's damage was prevented by the shield counter";
}

// -1/-1 counters are damage the creature deals, not the spell that made it fight.
TEST_F(FightKeywordsTest, WitherAndInfectDamageIsRecordedForTheFighterAndItsController)
{
    startGame();
    Server_Card *golem = put(players[0], "Test Golem");
    for (const char *name : {"Test Blight", "Test Phyrex"}) {
        Server_Card *horror = put(players[1], name);
        GameEventStorage ges;
        ASSERT_EQ(duel(golem, horror, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_GT(minusCounters(golem), 0);
        EXPECT_EQ(recordedController(horror), players[1]->getPlayerId()) << name;
        GameEventStorage undo;
        ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
        EXPECT_EQ(minusCounters(golem), 0) << name;
    }
}

} // namespace

/// A line the server can't apply only stops the damage it may be about.
TEST_F(FightKeywordsTest, AFightAsksEachLineAboutTheDamageItDeals)
{
    const struct
    {
        const char *line;
        int holder;
        bool stops;
    } cases[] = {
        {"Test Ward", 1, false},       // damage to its controller
        {"Test Battleward", 1, false}, // combat damage
        {"Test Fury", 0, false},       // damage by the sources of a player with no fighter
        // The damage planner applies a doubling line (CR 614.1, 616) instead of leaving the fight to the players.
        {"Test Fury", 1, false},
        {"Test Fury", 2, false},
    };
    for (const auto &each : cases) {
        SCOPED_TRACE(std::string(each.line) + " of player " + std::to_string(each.holder));
        delete game;
        startGame();
        put(players[each.holder], each.line);
        Server_Card *bear = put(players[1], "Test Bear");
        Server_Card *golem = put(players[2], "Test Golem");
        GameEventStorage ges;
        duel(bear, golem, ges);
        EXPECT_EQ(refusalOf(ges).contains(QStringLiteral("changes how damage is dealt")), each.stops)
            << refusalOf(ges).toStdString();
        if (std::string(each.line) != "Test Fury" || each.holder != 1) {
            EXPECT_EQ(golem->getDamage(), 2); // the golem's own damage to the bear is the one Fury doubles
        } else {
            EXPECT_FALSE(onTable(players[2], golem)) << "the bear's 2 is doubled to the golem's 4 toughness";
        }
    }
}

/// The fight doesn't turn damage into counters, so a fighter that would get them stays with the players.
TEST_F(FightKeywordsTest, AFighterThatGetsCountersInsteadStaysManual)
{
    startGame();
    Server_Card *hydra = put(players[1], "Test Hydra");
    Server_Card *bear = put(players[2], "Test Bear");
    GameEventStorage ges;
    duel(hydra, bear, ges);
    // The damage planner puts the counters the line asks for instead of leaving the fight to the players.
    EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
    EXPECT_EQ(hydra->getDamage(), 0);
}

TEST_F(FightKeywordsTest, EachDamageAsksEachLineAboutTheDamageItDeals)
{
    for (const int holder : {0, 1}) {
        SCOPED_TRACE(holder);
        delete game;
        startGame();
        put(players[0], "Test Bear");
        put(players[1], "Test Ward");
        put(players[holder], "Test Fury");
        Server_Card *golem = put(players[2], "Test Golem");
        GameEventStorage ges;
        cast("Test Barrage", {golem}, ges);
        // The damage planner doubles the bear's damage when its controller holds the Fury, instead of refusing.
        EXPECT_TRUE(refusalOf(ges).isEmpty()) << refusalOf(ges).toStdString();
        if (holder == 1) {
            EXPECT_EQ(golem->getDamage(), 3);
        } else {
            EXPECT_FALSE(onTable(players[2], golem)) << "3 doubled is 6 on a 4/4";
        }
    }
}

// CR 708.2a: being face down takes a permanent's own abilities, not the keywords an Equipment gives it.
TEST_F(FightKeywordsTest, AFaceDownFighterKeepsTheKeywordsItsEquipmentGives)
{
    startGame();
    Server_Card *snake = put(players[1], "Test Blight"); // its own Wither stays hidden
    Server_Card *collar = put(players[1], "Test Collar");
    Server_Card *golem = put(players[2], "Test Golem");
    snake->setFaceDown(true);
    snake->setPT(QStringLiteral("2/2"));
    attach(players[1], collar, snake);
    const int before = life(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(duel(snake, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(onTable(players[2], golem)) << "2 deathtouch damage is lethal";
    EXPECT_EQ(life(players[1]), before + 2);
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(life(players[1]), before);
    EXPECT_EQ(minusCounters(zone(players[2], ZoneNames::TABLE)->getCards().first()), 0);
}

TEST_F(FightKeywordsTest, OneShieldCounterCoversTwoNonCombatHitsOfOneEvent)
{
    // CR 122.1c, 120.2: the shield counter holds for every hit of the event, combat or not: the one rule is
    // EventShieldCounters, used by applyDamageEvent and the planner alike.
    startGame();
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    const auto shields = [&] { return golem->getCounter(golem->counterIdForType(QStringLiteral("shield"))); };
    ASSERT_TRUE(golem->setCounterByType(QStringLiteral("shield"), 2));
    ASSERT_TRUE(damageplanner::EventShieldCounters::held(game, golem));
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    damageplanner::DamageEventOptions options;
    options.ges = &ges;
    options.undoSteps = &undoSteps;
    options.combat = false;
    QList<damageplanner::DamageEventHit> hits;
    for (const Server_Card *source : {first, second}) {
        damageplanner::DamageEventHit hit;
        hit.source = source;
        hit.sourceController = players[0];
        hit.victim = players[2];
        hit.victimCard = golem;
        hit.amount = 3;
        hits.append(hit);
    }
    const QString refusal = damageplanner::applyDamageEvent(game, server.library, hits, options);
    ASSERT_TRUE(refusal.isEmpty()) << refusal.toStdString();
    EXPECT_EQ(golem->getDamage(), 0) << "both hits are prevented";
    EXPECT_EQ(shields(), 1) << "two hits, one event, one counter";
}

TEST(EventShieldCountersTest, ACounterSpentForAnEventCoversOnlyPreventableHitsOnThatCard)
{
    damageplanner::EventShieldCounters counters;
    Server_Card *dummy = nullptr;
    EXPECT_FALSE(counters.covers(dummy, false));
    const Server_Card *card = reinterpret_cast<const Server_Card *>(0x10);
    EXPECT_FALSE(counters.covers(card, false));
    counters.spend(card);
    EXPECT_TRUE(counters.covers(card, false));
    EXPECT_FALSE(counters.covers(card, true)) << "damage that can't be prevented is dealt (CR 615.12)";
    counters.clear();
    EXPECT_FALSE(counters.covers(card, false));
}

// #4862: a face-down permanent still keeps keywords granted from outside, so an unreadable grant that may give a
// damage-changing keyword (Lifelink, Deathtouch) must be refused without leaking the hidden name.
TEST_F(FightKeywordsTest, AFaceDownFighterWithUnreadableDamageKeywordGrantIsRefused)
{
    for (const char *grant : {"Test Bad Lifelink", "Test Bad Deathtouch"}) {
        SCOPED_TRACE(grant);
        delete game;
        startGame();
        put(players[1], grant);
        Server_Card *bear = put(players[1], "Test Bear");
        Server_Card *golem = put(players[2], "Test Golem");
        bear->setFaceDown(true);
        bear->setPT(QStringLiteral("2/2"));
        const int before = life(players[1]);
        GameEventStorage ges;
        EXPECT_NE(duel(bear, golem, ges), Response::RespOk);
        const QString reason = refusalOf(ges);
        EXPECT_TRUE(reason.contains(QStringLiteral("a face-down card"))) << reason.toStdString();
        EXPECT_FALSE(reason.contains(QStringLiteral("Test Bear"))) << reason.toStdString();
        EXPECT_EQ(golem->getDamage(), 0);
        EXPECT_EQ(bear->getDamage(), 0);
        EXPECT_EQ(life(players[1]), before);
        EXPECT_TRUE(onTable(players[1], bear));
        EXPECT_TRUE(onTable(players[2], golem));
    }
}

// #4862: an unreadable grant that only affects Flying does not change what damage does.
TEST_F(FightKeywordsTest, AFaceDownFighterWithUnreadableFlyingGrantStillDealsDamage)
{
    startGame();
    put(players[1], "Test Bad Flying");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    bear->setFaceDown(true);
    bear->setPT(QStringLiteral("2/2"));
    GameEventStorage ges;
    ASSERT_EQ(duel(bear, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_FALSE(onTable(players[1], bear));
}

// #4862: if an unreadable Flying grant feeds a static granting Lifelink to creatures with flying, Lifelink is in
// doubt too and the fight is refused without leaking the hidden name.
TEST_F(FightKeywordsTest, AFaceDownFighterWithUnreadableFlyingFeedingLifelinkIsRefused)
{
    startGame();
    put(players[1], "Test Bad Flying");
    put(players[1], "Test Fly Lifelink");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    bear->setFaceDown(true);
    bear->setPT(QStringLiteral("2/2"));
    GameEventStorage ges;
    EXPECT_NE(duel(bear, golem, ges), Response::RespOk);
    const QString reason = refusalOf(ges);
    EXPECT_TRUE(reason.contains(QStringLiteral("a face-down card"))) << reason.toStdString();
    EXPECT_FALSE(reason.contains(QStringLiteral("Test Bear"))) << reason.toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);
    EXPECT_TRUE(onTable(players[1], bear));
    EXPECT_TRUE(onTable(players[2], golem));
}

// #4862: the same rule applies to a face-up fighter.
TEST_F(FightKeywordsTest, AFaceUpFighterRefusesUnreadableLifelinkAndDealsUnreadableFlying)
{
    startGame();
    put(players[1], "Test Bad Lifelink");
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *golem = put(players[2], "Test Golem");
    GameEventStorage refused;
    EXPECT_NE(duel(bear, golem, refused), Response::RespOk);
    EXPECT_TRUE(refusalOf(refused).contains(QStringLiteral("can't tell what Test Bear does")))
        << refusalOf(refused).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(bear->getDamage(), 0);

    delete game;
    startGame();
    put(players[1], "Test Bad Flying");
    bear = put(players[1], "Test Bear");
    golem = put(players[2], "Test Golem");
    GameEventStorage dealt;
    ASSERT_EQ(duel(bear, golem, dealt), Response::RespOk) << refusalOf(dealt).toStdString();
    EXPECT_EQ(golem->getDamage(), 2);
    EXPECT_FALSE(onTable(players[1], bear));
}

// #4862: a face-down source whose last-known facts have keywordsKnown = false is refused, without leaking its name.
TEST_F(FightKeywordsTest, DamageRefusalRefusesFaceDownSourceWithUnknownLastKnownKeywords)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    Server_Card *spell = put(players[0], "Test Duel", ZoneNames::STACK);
    bear->setFaceDown(true);
    rules::CardFace face;
    QList<damageplanner::Step> steps;
    QSet<const Server_Card *> leaving;
    damageplanner::DamagePlanner planner(game, server.library, {players[0], players[1], players[2]}, players[0], spell,
                                         nullptr, face, false, steps, leaving, {});
    rules::CardFacts unknown;
    unknown.keywordsKnown = false;
    const QString reason = planner.damageRefusal(bear, false, {}, &unknown);
    EXPECT_TRUE(reason.contains(QStringLiteral("a face-down card"))) << reason.toStdString();
    EXPECT_FALSE(reason.contains(QStringLiteral("Test Bear"))) << reason.toStdString();
}

// #4862: a permanent's own triggered damage reads ownSourceKeywords and must also refuse an unreadable Lifelink grant,
// while an unreadable Flying grant still deals its damage.
TEST_F(FightKeywordsTest, OwnTriggeredDamageRefusesUnreadableLifelinkAndDealsUnreadableFlying)
{
    const auto enter = [this](Server_Player *player, const QString &name) {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    };
    const auto findTrigger = [](Server_Player *player) -> Server_Card * {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    };

    startGame();
    put(players[1], "Test Bad Lifelink");
    Server_Card *golem = put(players[2], "Test Golem");
    enter(players[1], "Test Pinger");
    Server_Card *trigger = findTrigger(players[1]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[1], trigger, golem), Response::RespOk);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[1], trigger, refused), Response::RespOk);
    EXPECT_TRUE(refusalOf(refused).contains(QStringLiteral("can't tell what Test Pinger does")))
        << refusalOf(refused).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);

    delete game;
    startGame();
    put(players[1], "Test Bad Flying");
    golem = put(players[2], "Test Golem");
    enter(players[1], "Test Pinger");
    trigger = findTrigger(players[1]);
    ASSERT_NE(trigger, nullptr);
    ASSERT_EQ(arrow(players[1], trigger, golem), Response::RespOk);
    GameEventStorage dealt;
    ASSERT_EQ(resolve(players[1], trigger, dealt), Response::RespOk) << refusalOf(dealt).toStdString();
    EXPECT_EQ(golem->getDamage(), 1);
}

// #4862 / #4948: AbilityLossKind::Unknown on a creature with a damage keyword must not be masked by an unrelated
// uncertain Flying grant.
TEST_F(FightKeywordsTest, AbilityLossUnknownWithUnrelatedFlyingGrantIsRefused)
{
    startGame();
    put(players[1], "Test Self Remover");
    put(players[1], "Test Bad Flying");
    Server_Card *leech = put(players[1], "Test Leech");
    Server_Card *golem = put(players[2], "Test Golem");
    ASSERT_EQ(abilityLossOf(game, server.library, leech).kind, AbilityLossKind::Unknown);

    GameEventStorage ges;
    EXPECT_NE(duel(leech, golem, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("can't tell what Test Leech does")))
        << refusalOf(ges).toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
    EXPECT_EQ(leech->getDamage(), 0);
}

// #4862: prepareDamageHits routes !keywordsKnown sources through damageKeywordsInDoubt and refuses off-battlefield
// unknown sources (including face-down ones) without leaking hidden names.
TEST_F(FightKeywordsTest, UnscriptedSourceUsesDamageKeywordsInDoubtAndRefusesOffBattlefield)
{
    const auto dealTwo = [this](Server_Card *source, Server_Card *target) {
        GameEventStorage ges;
        QList<ResolveUndoStep> undoSteps;
        damageplanner::DamageEventOptions options;
        options.ges = &ges;
        options.undoSteps = &undoSteps;
        damageplanner::DamageEventHit hit;
        hit.source = source;
        hit.sourceController = players[1];
        hit.victim = players[2];
        hit.victimCard = target;
        hit.amount = 2;
        return damageplanner::applyDamageEvent(game, server.library, {hit}, options);
    };

    startGame();
    put(players[1], "Test Bad Flying");
    Server_Card *mystery = put(players[1], "Mystery Token");
    Server_Card *golem = put(players[2], "Test Golem");
    ASSERT_FALSE(serverrules::factsOf(server.library, mystery, true, false).keywordsKnown);
    const QString allowed = dealTwo(mystery, golem);
    EXPECT_TRUE(allowed.isEmpty()) << allowed.toStdString();
    EXPECT_EQ(golem->getDamage(), 2);

    delete game;
    startGame();
    put(players[1], "Test Bad Lifelink");
    mystery = put(players[1], "Mystery Token");
    golem = put(players[2], "Test Golem");
    const QString refusedLifelink = dealTwo(mystery, golem);
    EXPECT_TRUE(refusedLifelink.contains(QStringLiteral("can't tell what Mystery Token does")))
        << refusedLifelink.toStdString();
    EXPECT_EQ(golem->getDamage(), 0);

    delete game;
    startGame();
    mystery = put(players[1], "Mystery Token", ZoneNames::GRAVE);
    mystery->setFaceDown(true);
    golem = put(players[2], "Test Golem");
    const QString refusedOffTable = dealTwo(mystery, golem);
    EXPECT_TRUE(refusedOffTable.contains(QStringLiteral("a face-down card"))) << refusedOffTable.toStdString();
    EXPECT_FALSE(refusedOffTable.contains(QStringLiteral("Mystery Token"))) << refusedOffTable.toStdString();
    EXPECT_EQ(golem->getDamage(), 0);
}

// #4862: validateTokenFight checks damageKeywordsInDoubt for incomplete keywords on both the fighter and the token.
TEST_F(FightKeywordsTest, TokenFightRefusalChecksIncompleteKeywords)
{
    const auto check = [this](Server_Card *fighter, const rules::CardFacts &token) {
        EffectPlanContext ctx;
        ctx.game = game;
        ctx.caster = players[0];
        ctx.library = &server.library;
        ctx.players = {players[0], players[1], players[2]};
        ctx.tokenFightDeathModeled = true;
        return effecthandlers::tokenFightRefusal(ctx, rules::ScriptAbility(), fighter, players[1], token, 1, false);
    };

    rules::CardFacts token;
    token.powerKnown = true;
    token.power = 2;
    token.toughness = 2;
    token.keywordsKnown = true;
    token.keywordsIncomplete = false;
    token.types = {QStringLiteral("Creature")};
    token.typesKnown = true;

    startGame();
    put(players[1], "Test Bad Flying");
    Server_Card *bear = put(players[1], "Test Bear");
    const QString flyingOk = check(bear, token);
    EXPECT_TRUE(flyingOk.isEmpty()) << flyingOk.toStdString();

    rules::CardFacts incompleteToken = token;
    incompleteToken.keywordsIncomplete = true;
    const QString refusedToken = check(bear, incompleteToken);
    EXPECT_TRUE(refusedToken.contains(QStringLiteral("keywords of a fighter are not known")))
        << refusedToken.toStdString();

    delete game;
    startGame();
    put(players[1], "Test Self Remover");
    put(players[1], "Test Bad Flying");
    Server_Card *leech = put(players[1], "Test Leech");
    ASSERT_EQ(abilityLossOf(game, server.library, leech).kind, AbilityLossKind::Unknown);
    const QString refusedFighter = check(leech, token);
    EXPECT_TRUE(refusedFighter.contains(QStringLiteral("keywords of a fighter are not known")))
        << refusedFighter.toStdString();
}

// #4862: sourceKeywordDamage (via planReplacementBody redirect) uses keywordStateInDoubt on !keywordsKnown sources
// and refuses off-battlefield face-down sources without leaking hidden names.
TEST_F(FightKeywordsTest, RedirectSourceKeywordDamageHandlesUnscriptedAndOffBattlefieldSources)
{
    rules::CardFace face;
    face.replacements.append(rules::ScriptAbility::parse(
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send")));
    face.svars.insert(QStringLiteral("Send"),
                      QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card"));
    const rules::ReplacementSpec spec = rules::ReplacementSpec::parse(face, face.replacements[0]);
    ASSERT_EQ(spec.kind, rules::ReplacementSpec::DamageBodyLine);
    ASSERT_EQ(spec.damageBody().api, rules::ReplacementSpec::DamageBody::Redirect);

    const auto planRedirect = [this, &face, &spec](Server_Card *damageSource, Server_Card *holder) {
        EffectPlanContext outer;
        outer.game = game;
        outer.caster = players[0];
        outer.library = &server.library;
        outer.players = {players[0], players[1], players[2]};
        effecthandlers::ReplacementBodyRequest req{outer, holder, players[0], players[0], face, spec};
        req.replacedAmount = 2;
        req.replacedSourceCard = damageSource;
        req.replacedSourceControllerId = players[1]->getPlayerId();
        req.captureRedirect = true;
        Server_Player *rp = nullptr;
        Server_Card *rc = nullptr;
        int ra = 0;
        req.redirectPlayerOut = &rp;
        req.redirectCardOut = &rc;
        req.redirectAmountOut = &ra;
        QList<std::shared_ptr<PlannedEffect>> planned;
        return effecthandlers::planReplacementBody(req, planned);
    };

    startGame();
    put(players[1], "Test Bad Flying");
    Server_Card *mystery = put(players[1], "Mystery Token");
    Server_Card *golem = put(players[0], "Test Golem");
    ASSERT_FALSE(serverrules::factsOf(server.library, mystery, true, false).keywordsKnown);
    const QString allowed = planRedirect(mystery, golem);
    EXPECT_TRUE(allowed.isEmpty()) << allowed.toStdString();

    delete game;
    startGame();
    put(players[1], "Test Bad Lifelink");
    mystery = put(players[1], "Mystery Token");
    golem = put(players[0], "Test Golem");
    const QString refusedLifelink = planRedirect(mystery, golem);
    EXPECT_TRUE(refusedLifelink.contains(QStringLiteral("can't tell what Mystery Token does")))
        << refusedLifelink.toStdString();

    delete game;
    startGame();
    mystery = put(players[1], "Mystery Token", ZoneNames::GRAVE);
    mystery->setFaceDown(true);
    golem = put(players[0], "Test Golem");
    const QString refusedOffTable = planRedirect(mystery, golem);
    EXPECT_TRUE(refusedOffTable.contains(QStringLiteral("a face-down card"))) << refusedOffTable.toStdString();
    EXPECT_FALSE(refusedOffTable.contains(QStringLiteral("Mystery Token"))) << refusedOffTable.toStdString();
}

// #4862: uncertain CantHaveKeyword$ Lifelink must still refuse alongside unrelated Test Bad Flying, while uncertain
// RemoveKeyword$ Flying on a creature without Flying must not falsely refuse.
TEST_F(FightKeywordsTest, CantHaveLifelinkUncertainRefusesAndIrrelevantRemoveFlyingAllows)
{
    startGame();
    put(players[1], "Test Cant Lifelink Maybe");
    put(players[1], "Test Bad Flying");
    Server_Card *leech = put(players[1], "Test Leech");
    leech->setPT(QStringLiteral("*/*"));
    const rules::CardFacts leechFacts = serverrules::factsOf(server.library, leech, true, false);
    ASSERT_TRUE(leechFacts.keywordsKnown);
    ASSERT_TRUE(leechFacts.keywordsIncomplete);
    EXPECT_TRUE(damageplanner::damageKeywordsInDoubt(server.library, leech, true, true));

    delete game;
    startGame();
    put(players[1], "Test Remove Flying Maybe");
    Server_Card *bear = put(players[1], "Test Bear");
    bear->setPT(QStringLiteral("*/*"));
    bool unknown = false;
    bool unscopedUnknown = false;
    QStringList uncertain;
    (void)combatKeywordsOf(server.library, bear, &unknown, &uncertain, &unscopedUnknown);
    ASSERT_TRUE(unknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_TRUE(uncertain.isEmpty());
    EXPECT_FALSE(damageplanner::damageKeywordsInDoubt(server.library, bear, true, true));

    // Adding unrelated Test Bad Flying must not flip the answer either.
    put(players[1], "Test Bad Flying");
    const rules::CardFacts bearFacts = serverrules::factsOf(server.library, bear, true, false);
    ASSERT_TRUE(bearFacts.keywordsKnown);
    ASSERT_TRUE(bearFacts.keywordsIncomplete);
    EXPECT_FALSE(damageplanner::damageKeywordsInDoubt(server.library, bear, true, true));

    // Undecided CantHaveKeyword$ Lifelink on a creature without lifelink must not falsely refuse.
    delete game;
    startGame();
    put(players[1], "Test Cant Lifelink Maybe");
    bear = put(players[1], "Test Bear");
    bear->setPT(QStringLiteral("*/*"));
    unknown = false;
    unscopedUnknown = false;
    uncertain.clear();
    (void)combatKeywordsOf(server.library, bear, &unknown, &uncertain, &unscopedUnknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_FALSE(uncertain.contains(QStringLiteral("Lifelink")));
    EXPECT_FALSE(damageplanner::damageKeywordsInDoubt(server.library, bear, true, true));
}

// #4862 / #4948: AbilityLossKind::Unknown must only refuse when a damage keyword could actually be lost (not on
// Serra Angel under Humility + March of the Machines), while a Lifelink creature still refuses even alongside
// unrelated Test Bad Flying.
TEST_F(FightKeywordsTest, AbilityLossUnknownScopesToCreatureKeywords)
{
    startGame();
    put(players[1], "Test Humility");
    put(players[1], "Test March");
    Server_Card *serra = put(players[1], "Test Serra");
    Server_Card *golem = put(players[2], "Test Golem");
    EXPECT_EQ(abilityLossOf(game, server.library, serra).kind, AbilityLossKind::Unknown);
    bool unknown = false;
    bool unscopedUnknown = false;
    QStringList uncertain;
    (void)combatKeywordsOf(server.library, serra, &unknown, &uncertain, &unscopedUnknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_FALSE(damageplanner::damageKeywordsInDoubt(server.library, serra, true, unknown));
    GameEventStorage ges;
    EXPECT_EQ(duel(serra, golem, ges), Response::RespOk) << refusalOf(ges).toStdString();

    delete game;
    startGame();
    put(players[1], "Test Self Remover");
    put(players[1], "Test Bad Flying");
    Server_Card *leech = put(players[1], "Test Leech");
    ASSERT_EQ(abilityLossOf(game, server.library, leech).kind, AbilityLossKind::Unknown);
    unknown = false;
    unscopedUnknown = false;
    uncertain.clear();
    (void)combatKeywordsOf(server.library, leech, &unknown, &uncertain, &unscopedUnknown);
    ASSERT_TRUE(unknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_TRUE(uncertain.contains(QStringLiteral("Lifelink")));
    EXPECT_TRUE(damageplanner::damageKeywordsInDoubt(server.library, leech, true, true));
}

// #4950 / #4952: Copied permanents must inspect the copied card's face (via printedFaceOf), never the Clone's own
// empty script; unscripted copy targets stay unscopedUnknown; and definite CantHaveKeyword$ must not be re-added by
// an undecided CantHaveKeyword$ for the same keyword.
TEST_F(FightKeywordsTest, CloneCopyUnderAbilityLossUnknownAndCantHave)
{
    // (1) Clone copying Test Leech (Lifelink) under AbilityLossKind::Unknown must refuse.
    startGame();
    put(players[1], "Test Humility");
    put(players[1], "Test March");
    Server_Card *clone = put(players[1], "Test Clone");
    clone->setCopyOf(QStringLiteral("Test Leech"));
    Server_Card *golem = put(players[2], "Test Golem");
    ASSERT_EQ(abilityLossOf(game, server.library, clone).kind, AbilityLossKind::Unknown);
    bool unknown = false;
    bool unscopedUnknown = false;
    QStringList uncertain;
    (void)combatKeywordsOf(server.library, clone, &unknown, &uncertain, &unscopedUnknown);
    ASSERT_TRUE(unknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_TRUE(uncertain.contains(QStringLiteral("Lifelink")));
    EXPECT_TRUE(damageplanner::damageKeywordsInDoubt(server.library, clone, true, unknown));
    GameEventStorage ges;
    EXPECT_NE(duel(clone, golem, ges), Response::RespOk);

    // (2) Clone copying an unscripted card under AbilityLossKind::Unknown must set unscopedUnknown and refuse.
    delete game;
    startGame();
    put(players[1], "Test Humility");
    put(players[1], "Test March");
    clone = put(players[1], "Test Clone");
    clone->setCopyOf(QStringLiteral("Mystery Token"));
    golem = put(players[2], "Test Golem");
    ASSERT_EQ(abilityLossOf(game, server.library, clone).kind, AbilityLossKind::Unknown);
    unknown = false;
    unscopedUnknown = false;
    uncertain.clear();
    (void)combatKeywordsOf(server.library, clone, &unknown, &uncertain, &unscopedUnknown);
    ASSERT_TRUE(unknown);
    EXPECT_TRUE(unscopedUnknown);
    EXPECT_TRUE(damageplanner::damageKeywordsInDoubt(server.library, clone, true, unknown));
    GameEventStorage ges2;
    EXPECT_NE(duel(clone, golem, ges2), Response::RespOk);

    // (3) Undecided CantHaveKeyword$ Lifelink on a Clone copying Test Leech must flag Lifelink as uncertain.
    delete game;
    startGame();
    put(players[1], "Test Cant Lifelink Maybe");
    clone = put(players[1], "Test Clone");
    clone->setCopyOf(QStringLiteral("Test Leech"));
    clone->setPT(QStringLiteral("*/*"));
    unknown = false;
    unscopedUnknown = false;
    uncertain.clear();
    (void)combatKeywordsOf(server.library, clone, &unknown, &uncertain, &unscopedUnknown);
    ASSERT_TRUE(unknown);
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_TRUE(uncertain.contains(QStringLiteral("Lifelink")));
    EXPECT_TRUE(damageplanner::damageKeywordsInDoubt(server.library, clone, true, unknown));

    // (4) Definite CantHaveKeyword$ Lifelink + undecided CantHaveKeyword$ Lifelink must keep Lifelink stripped and
    // not re-add it via grantedKeywordsOf::finish() (with or without AbilityLossKind::Unknown).
    delete game;
    startGame();
    put(players[1], "Test Self Remover");
    put(players[1], "Test Cant Lifelink All");
    put(players[1], "Test Cant Lifelink Maybe");
    clone = put(players[1], "Test Clone");
    clone->setCopyOf(QStringLiteral("Test Leech"));
    clone->setPT(QStringLiteral("*/*"));
    ASSERT_EQ(abilityLossOf(game, server.library, clone).kind, AbilityLossKind::Unknown);
    const GrantedKeywords granted = grantedKeywordsOf(game, server.library, clone);
    EXPECT_FALSE(granted.keywords.contains(QStringLiteral("Lifelink")));
    EXPECT_FALSE(granted.uncertainKeywords.contains(QStringLiteral("Lifelink")));
    EXPECT_FALSE(granted.unscopedUnknown);

    delete game;
    startGame();
    put(players[1], "Test Cant Lifelink All");
    put(players[1], "Test Cant Lifelink Maybe");
    clone = put(players[1], "Test Clone");
    clone->setCopyOf(QStringLiteral("Test Leech"));
    clone->setPT(QStringLiteral("*/*"));
    unknown = false;
    unscopedUnknown = false;
    uncertain.clear();
    const QStringList kws = combatKeywordsOf(server.library, clone, &unknown, &uncertain, &unscopedUnknown);
    EXPECT_FALSE(unknown);
    EXPECT_FALSE(kws.contains(QStringLiteral("Lifelink")));
    EXPECT_FALSE(uncertain.contains(QStringLiteral("Lifelink")));
    EXPECT_FALSE(unscopedUnknown);
    EXPECT_FALSE(damageplanner::damageKeywordsInDoubt(server.library, clone, true, unknown));
}
