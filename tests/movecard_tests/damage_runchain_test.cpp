/** @file damage_runchain_test.cpp
 *  @brief C3b: combat damage replaced by a `ReplaceWith$ Mill/GainLife` body that reads the damage amount.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "player_edit_helpers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
    {"mind", "Name:Test Mind\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
             "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
             "ReplaceWith$ Hit | AlwaysReplace$ True | PreventionEffect$ True | ExecuteMode$ PerSource\n"
             "SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"soother", "Name:Test Soother\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                "PreventionEffect$ True\n"
                "SVar:Hit:DB$ GainLife | Defined$ ReplacedTarget | LifeAmount$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"bubble", "Name:Test Bubble\nManaCost:1\nTypes:Enchantment\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit\n"
               "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X\n"
               "SVar:X:ReplaceCount$DamageAmount\n"},
    {"lives", "Name:Test Lives\nManaCost:1\nTypes:Enchantment\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
              "PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource\n"
              "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ INCARNATION | CounterNum$ 1\n"},
    {"chain", "Name:Test Chain\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
              "ReplaceWith$ Hit | AlwaysReplace$ True | PreventionEffect$ True\n"
              "SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X | SubAbility$ Next\n"
              "SVar:X:ReplaceCount$DamageAmount\nSVar:Next:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    // A graveyard redirect (the Rest in Peace shape): milled cards go to exile instead.
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Exiled\n"
     "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    // Bodies of a damage replacement held by the attacker's side, so the damaged player isn't the holder's controller.
    {"leechgain", "Name:Test Leech Gain\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n"
                  "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Opponent | ReplaceWith$ Hit | "
                  "PreventionEffect$ True | AlwaysReplace$ True\n"
                  "SVar:Hit:DB$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:ReplaceCount$DamageAmount\n"},
    {"leechcounter", "Name:Test Leech Counter\nManaCost:1\nTypes:Enchantment\n"
                     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Opponent | ReplaceWith$ Hit | "
                     "PreventionEffect$ True | AlwaysReplace$ True\n"
                     "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X\n"
                     "SVar:X:ReplaceCount$DamageAmount\n"},
    {"nocounters", "Name:Test No Counters\nManaCost:1\nTypes:Enchantment\n"
                   "S:Mode$ CantPutCounter | ValidCard$ Enchantment | CounterType$ DEPLETION | Description$ x\n"},
    // An AddCounter replacement whose body the server can't apply.
    {"oddity", "Name:Test Oddity\nManaCost:1\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Enchantment | ReplaceWith$ Mystery | "
               "Description$ x\n"
               "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
    // Test Bubble with a further link, so its body is planned as a chain.
    {"bubblechain", "Name:Test Bubble Chain\nManaCost:1\nTypes:Enchantment\n"
                    "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit\n"
                    "SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X | "
                    "SubAbility$ Next\n"
                    "SVar:X:ReplaceCount$DamageAmount\nSVar:Next:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    // S2b: damage to you is dealt to the card this permanent remembers instead.
    {"redirector", "Name:Test Redirector\nManaCost:1 W\nTypes:Creature Human\nPT:1/6\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                   "DamageTarget$ Remembered\n"
                   "SVar:Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card\n"},
    // S2b: damage to any player is dealt to this permanent's controller instead.
    {"mirror", "Name:Test Mirror\nManaCost:1 W\nTypes:Creature Human\nPT:1/6\n"
               "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | ReplaceWith$ Send | "
               "DamageTarget$ You\n"
               "SVar:Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ You | VarType$ Player\n"},
    // S2b: damage to you is dealt to the controller of the damage's source instead.
    {"backlash", "Name:Test Backlash\nManaCost:1 W\nTypes:Creature Human\nPT:1/6\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                 "DamageTarget$ ReplacedSourceController\n"
                 "SVar:Send:DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | "
                 "VarType$ Player\n"},
    // S2b: the next 1 damage to you is dealt to the card this permanent remembers instead.
    {"splitter", "Name:Test Splitter\nManaCost:1 W\nTypes:Creature Human\nPT:1/6\n"
                 "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | "
                 "DamageTarget$ Remembered | Amount$ 1\n"
                 "SVar:Send:DB$ ReplaceSplitDamage | DamageTarget$ Remembered\n"},
    {"sponge", "Name:Test Sponge\nManaCost:1\nTypes:Creature Wall\nPT:0/20\n"},
    // The doubling body already runs as a DamageAmountLine (F2-3).
    {"doubler", "Name:Test Doubler\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgTwice\n"
                "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    // S2b: the same body with `ValidTarget$ Permanent,Player` (Furnace of Rath): any victim is doubled.
    {"doublerall", "Name:Test Doubler All\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
                   "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | "
                   "ValidTarget$ Permanent,Player | ReplaceWith$ DmgTwice\n"
                   "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
                   "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Mind",       "Test Soother",       "Test Chain",       "Test Bubble",      "Test Lives",
          "Test Bolt",       "Test Bolt",          "Test Redirector",  "Test Mirror",      "Test Backlash",
          "Test Splitter",   "Test Sponge",        "Test Doubler",     "Test Doubler All", "Test Voidstone",
          "Test Leech Gain", "Test Leech Counter", "Test No Counters", "Test Oddity",      "Test Bubble Chain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 22; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageRunchainTest : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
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

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (auto *card = dynamic_cast<Server_Card *>(target)) {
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

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_ArrowTarget *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    static QString noticeText(const GameEventStorage &ges)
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

    /// Why the combat damage was refused; empty when it was not.
    static QString combatRefusal(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMBAT_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

/// Player 0's @p attackers attack player 1 and deal damage; any refusal is in @p ges.
Response::ResponseCode fight(Server_Game *game,
                             Server_Player *attacker,
                             Server_Player *defender,
                             const QList<Server_Card *> &attackers,
                             GameEventStorage &ges)
{
    ResponseContainer rc(0);
    Command_ConfirmCombat confirm;
    game->turn().setActivePhase(5);
    for (Server_Card *card : attackers) {
        Command_DeclareAttacker attack;
        attack.set_card_id(card->getId());
        attack.set_defender_player_id(defender->getPlayerId());
        attack.set_defender_card_id(-1);
        EXPECT_EQ(attacker->cmdDeclareAttacker(attack, rc, ges), Response::RespOk);
    }
    confirm.set_step(Command_ConfirmCombat::ATTACKERS);
    EXPECT_EQ(attacker->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    game->turn().setActivePhase(6);
    confirm.set_step(Command_ConfirmCombat::BLOCKERS);
    EXPECT_EQ(defender->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
    Command_DealCombatDamage deal;
    return attacker->cmdDealCombatDamage(deal, rc, ges);
}

int size(Server_Player *p, const char *name)
{
    return int(p->getZones().value(name)->getCards().size());
}

TEST_F(DamageRunchainTest, CombatDamageMillsEachOpponentForTheDamageAndUndoes)
{
    startGame();
    put(players[0], "Test Mind");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    const int deck0 = size(players[0], ZoneNames::DECK);
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int deck2 = size(players[2], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    ASSERT_EQ(size(players[1], ZoneNames::DECK), deck1 - 3);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2 - 3);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 3);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 3);
    EXPECT_EQ(size(players[0], ZoneNames::DECK), deck0);
    // The damage was replaced, not dealt.
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(size(players[2], ZoneNames::GRAVE), 0);
}

/// The body Mill runs each card through the graveyard replacements, as a run chain's Mill does (CR 614): with a
/// redirect in play the cards are exiled, and undo puts them back.
TEST_F(DamageRunchainTest, BodyMillGoesThroughTheGraveyardRedirectAndUndoes)
{
    startGame();
    put(players[0], "Test Mind");
    put(players[1], "Test Voidstone");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    const int deck1 = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 3);
    EXPECT_EQ(size(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[1], ZoneNames::EXILE), 0);
}

TEST_F(DamageRunchainTest, LifeIsNotLostAndTheVictimGainsInstead)
{
    startGame();
    put(players[1], "Test Soother");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "2/2");
    GameEventStorage ges;
    auto lifeOf = [](Server_Player *p) { return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = lifeOf(players[1]);
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before + 2);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

int countersOn(Server_Card *card, const QString &type)
{
    return card->getCounter(card->counterIdForType(type));
}

TEST_F(DamageRunchainTest, DamageToYouPutsThatManyCountersOnTheHolderAndUndoes)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    auto lifeOf = [](Server_Player *p) { return p->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(); };
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before); // "instead": the damage is not dealt
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 0);
}

// The GainLife and PutCounter bodies run the shared body effects: the holder's controller (the attacker here, not
// the damaged player) is who gains the life and whose permanent gets the counters.
TEST_F(DamageRunchainTest, GainLifeBodyGoesToTheHolderControllerNotTheDamagedPlayer)
{
    startGame();
    put(players[0], "Test Leech Gain");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "2/2");
    const int attackerBefore = lifeOf(players[0]);
    const int defenderBefore = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), attackerBefore + 2);
    EXPECT_EQ(lifeOf(players[1]), defenderBefore); // replaced, and nothing gained there
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), attackerBefore);
    EXPECT_EQ(lifeOf(players[1]), defenderBefore);
}

TEST_F(DamageRunchainTest, PutCounterBodyLandsOnTheHolderOfTheAttackersSide)
{
    startGame();
    Server_Card *leech = put(players[0], "Test Leech Counter");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(leech->getZone()->getPlayer(), players[0]);
    EXPECT_EQ(countersOn(leech, QStringLiteral("depletion")), 3);
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(countersOn(leech, QStringLiteral("depletion")), 0);
}

/// The static stops the counters, not the replacement: the damage is still not dealt.
TEST_F(DamageRunchainTest, ACantPutCounterStaticStopsTheCountersOfTheBody)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble");
    put(players[0], "Test No Counters");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    GameEventStorage ges;
    const int before = lifeOf(players[1]);
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 0);
}

/// A body that only puts counters is checked by combat itself (combatCounterRefusal).
TEST_F(DamageRunchainTest, AnAddCounterLineTheServerCantApplyRefusesTheCounterBody)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble");
    put(players[0], "Test Oddity");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    EXPECT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespContextError);
    EXPECT_EQ(combatRefusal(ges), QStringLiteral("Test Oddity changes how counters are put; send the damage by hand"));
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 0);
}

/// A body with further links is checked when the chain is planned (counterGate): no link of it runs.
TEST_F(DamageRunchainTest, AnAddCounterLineTheServerCantApplyRefusesTheWholeChain)
{
    startGame();
    Server_Card *bubble = put(players[1], "Test Bubble Chain");
    put(players[0], "Test Oddity");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "3/3");
    const int before = lifeOf(players[1]);
    const int hand = size(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespContextError);
    EXPECT_EQ(combatRefusal(ges), QStringLiteral("Test Oddity changes how this happens; resolve it by hand"));
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(countersOn(bubble, QStringLiteral("depletion")), 0);
    EXPECT_EQ(size(players[1], ZoneNames::HAND), hand);
}

TEST_F(DamageRunchainTest, OneCounterPerSourceNoMatterTheDamage)
{
    startGame();
    Server_Card *lives = put(players[1], "Test Lives");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "5/5");
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(countersOn(lives, QStringLiteral("incarnation")), 1);
    EXPECT_EQ(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40);
}

TEST_F(DamageRunchainTest, BodyWithAFurtherLinkRunsInOrderAndUndoes)
{
    startGame();
    put(players[0], "Test Chain");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    const int deck2 = size(players[2], ZoneNames::DECK);
    const int hand0 = size(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(fight(game, players[0], players[1], {bear}, ges), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1 - 2);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2 - 2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0 + 1);
    EXPECT_EQ(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount(), 40);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
    EXPECT_EQ(size(players[2], ZoneNames::DECK), deck2);
    EXPECT_EQ(size(players[0], ZoneNames::HAND), hand0);
}

TEST_F(DamageRunchainTest, AutomationOffLeavesTheDamageToThePlayers)
{
    startGame(false, false);
    put(players[0], "Test Mind");
    Server_Card *bear = put(players[0], "Test Bear");
    typePt(bear, "2/2");
    const int deck1 = size(players[1], ZoneNames::DECK);
    GameEventStorage ges;
    ResponseContainer rc(0);
    Command_DealCombatDamage deal;
    players[0]->cmdDealCombatDamage(deal, rc, ges);
    EXPECT_EQ(size(players[1], ZoneNames::DECK), deck1);
}

// S2b: a permanent-held `ReplaceEffect | Affected Remembered Card` body sends the damage to that card instead.
TEST_F(DamageRunchainTest, RedirectToARememberedCardTakesTheDamageAndUndoes)
{
    startGame();
    Server_Card *redirector = put(players[1], "Test Redirector");
    Server_Card *sponge = put(players[1], "Test Sponge");
    redirector->setRemembered({sponge}, {}, true);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(sponge->getDamage(), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(sponge->getDamage(), 0);
}

// S2b: `VarValue$ You | VarType$ Player` sends any player's damage to the line's controller.
TEST_F(DamageRunchainTest, RedirectToTheHolderControllerAndUndo)
{
    startGame();
    put(players[0], "Test Mirror");
    const int before0 = lifeOf(players[0]);
    const int before1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before1);
    EXPECT_EQ(lifeOf(players[0]), before0 - 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before0);
    EXPECT_EQ(lifeOf(players[1]), before1);
}

// S2b: `VarValue$ ReplacedSourceController` sends the damage to whoever controlled its source.
TEST_F(DamageRunchainTest, RedirectToTheSourceControllerAndUndo)
{
    startGame();
    put(players[1], "Test Backlash");
    const int before0 = lifeOf(players[0]);
    const int before1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before1);
    EXPECT_EQ(lifeOf(players[0]), before0 - 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before0);
    EXPECT_EQ(lifeOf(players[1]), before1);
}

// S2b: `ReplaceSplitDamage` sends only the next 1 damage; the rest is dealt normally. Undo takes back both halves.
TEST_F(DamageRunchainTest, SplitRedirectSendsOneAndDealsTheRestAndUndoes)
{
    startGame();
    Server_Card *splitter = put(players[1], "Test Splitter");
    Server_Card *sponge = put(players[1], "Test Sponge");
    splitter->setRemembered({sponge}, {}, true);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before - 2);
    EXPECT_EQ(sponge->getDamage(), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_EQ(sponge->getDamage(), 0);
}

// The DmgTwice body already runs as a DamageAmountLine (F2-3): the damage is doubled and undo restores it.
TEST_F(DamageRunchainTest, DoublingBodyDoublesTheDamageAndUndoes)
{
    startGame();
    put(players[1], "Test Doubler");
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[1], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before - 6);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

// S2b: `ValidTarget$ Permanent,Player` doubles damage to a permanent and to a player, and undo takes it back.
TEST_F(DamageRunchainTest, DoublingFromAPermanentAppliesToAPermanentAndAPlayerAndUndoes)
{
    startGame();
    put(players[1], "Test Doubler All");
    Server_Card *sponge = put(players[0], "Test Sponge");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], sponge, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(sponge->getDamage(), 6);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sponge->getDamage(), 0);

    const int before = lifeOf(players[1]);
    GameEventStorage ges2;
    ASSERT_EQ(bolt(players[0], players[1], ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before - 6);
    GameEventStorage undone2;
    ASSERT_EQ(undoResolve(players[0], undone2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

// S2b: a redirect that does not match the damaged player replaces nothing: the damage is dealt normally.
TEST_F(DamageRunchainTest, RedirectorThatDoesNotMatchLeavesThePlayerDamageAndUndoes)
{
    startGame();
    put(players[1], "Test Redirector"); // `ValidTarget$ You`: only its controller's damage
    const int before0 = lifeOf(players[0]);
    const int before1 = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], players[0], ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), before0 - 3);
    EXPECT_EQ(lifeOf(players[1]), before1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), before0);
    EXPECT_EQ(lifeOf(players[1]), before1);
}

// S2b: the same non-matching redirect does not touch damage to a permanent either.
TEST_F(DamageRunchainTest, RedirectorThatDoesNotMatchLeavesPermanentDamageAndUndoes)
{
    startGame();
    put(players[1], "Test Redirector");
    Server_Card *sponge = put(players[0], "Test Sponge");
    GameEventStorage ges;
    ASSERT_EQ(bolt(players[0], sponge, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(sponge->getDamage(), 3);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(sponge->getDamage(), 0);
}

} // namespace
