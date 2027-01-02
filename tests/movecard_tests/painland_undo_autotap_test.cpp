/** @file painland_undo_autotap_test.cpp
 *  @brief Undoing a painland's mana takes back every life change its damage made, for every player and once;
 *         auto-tap counts the damage that would really be dealt. Made-up cards with the lines of real ones; with
 *         FORGE_CARDSFOLDER set, the real script is read instead (under the made-up name).
 *  @ingroup Tests
 */

#include "game/server_arrow.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_response_containers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

struct Script
{
    const char *name;
    const char *realFile; ///< the card whose lines these are, in the cardsfolder (empty: made up)
    const char *text;     ///< everything after the name
};

const Script kScripts[] = {
    {"Test Wastes", "a/adarkar_wastes.txt",
     "ManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
     "A:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
     "SVar:DBPain:DB$ DealDamage | NumDmg$ 1 | Defined$ You\n"},
    {"Test Brass", "c/city_of_brass.txt",
     "ManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"
     "T:Mode$ Taps | ValidCard$ Card.Self | Execute$ TrigDamage | TriggerZones$ Battlefield\n"
     "SVar:TrigDamage:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"Test Glow", "c/candles_glow.txt",
     "ManaCost:1 W\nTypes:Instant Arcane\n"
     "A:SP$ PreventDamage | ValidTgts$ Any | Amount$ 3 | PreventionSubAbility$ GlowOfLife | ShieldEffectTarget$ You\n"
     "SVar:GlowOfLife:DB$ GainLife | Defined$ ShieldEffectTarget | LifeAmount$ PreventedDamage\n"},
    {"Test Furnace", "f/furnace_of_rath.txt",
     "ManaCost:1 R R R\nTypes:Enchantment\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card,Emblem | ValidTarget$ Permanent,Player | "
     "ReplaceWith$ DmgTwice\n"
     "SVar:DmgTwice:DB$ ReplaceEffect | VarName$ DamageAmount | VarValue$ X\n"
     "SVar:X:ReplaceCount$DamageAmount/Twice\n"},
    {"Test Emperion", "p/platinum_emperion.txt",
     "ManaCost:8\nTypes:Artifact Creature Golem\nPT:8/8\nS:Mode$ CantChangeLife | ValidPlayer$ You\n"},
    {"Test Hatchery", "e/eumidian_hatchery.txt",
     "ManaCost:no cost\nTypes:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ B | SubAbility$ DBPutCounter\n"
     "SVar:DBPutCounter:DB$ PutCounter | CounterType$ HATCHLING | CounterNum$ 1\n"},
    {"Test Bloodletter", "b/bloodletter_of_aclazotz.txt",
     "ManaCost:1 B B B\nTypes:Creature Vampire Demon\nPT:2/4\nK:Flying\n"
     "R:Event$ LifeReduced | ValidPlayer$ Opponent | PlayerTurn$ True | ReplaceWith$ LoseTwice | "
     "ActiveZones$ Battlefield\n"
     "SVar:LoseTwice:DB$ ReplaceEffect | VarName$ Amount | VarValue$ ReplaceCount$Amount/Twice\n"},
    {"Test Small Glow", "",
     "ManaCost:W\nTypes:Instant\n"
     "A:SP$ PreventDamage | ValidTgts$ Any | Amount$ 1 | PreventionSubAbility$ Gain | ShieldEffectTarget$ You\n"
     "SVar:Gain:DB$ GainLife | Defined$ ShieldEffectTarget | LifeAmount$ PreventedDamage\n"},
    {"Test Sheen", "",
     "ManaCost:2 W\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Land.YouCtrl | AddKeyword$ Lifelink\n"},
    {"Test Guard", "",
     "ManaCost:2 W\nTypes:Creature Human\nPT:2/6\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ DmgSelf | DamageTarget$ Self\n"
     "SVar:DmgSelf:DB$ ReplaceEffect | VarName$ Affected | VarValue$ Self | VarType$ Card\n"},
    {"Test Life Land", "", "Types:Land\nA:AB$ Mana | Cost$ T PayLife<1> | Produced$ W\n"},
    {"Test Tower", "", "Types:Land\nA:AB$ Mana | Cost$ T | Produced$ Any\n"},
    {"Test W", "", "ManaCost:W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"Test WW", "", "ManaCost:W W\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const Script &script : kScripts) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(script.name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class PainlandUndoAutoTapTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        const QString folder = QProcessEnvironment::systemEnvironment().value(QStringLiteral("FORGE_CARDSFOLDER"));
        for (const Script &script : kScripts) {
            QString text = QString::fromLatin1(script.text);
            if (!folder.isEmpty() && *script.realFile) {
                QFile file(folder + QLatin1Char('/') + QLatin1String(script.realFile));
                ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << script.realFile;
                text = QString::fromUtf8(file.readAll()).section(QLatin1Char('\n'), 1); // all but the Name line
            }
            server.library.addScript(QString::fromLatin1(script.name),
                                     QStringLiteral("Name:%1\n%2").arg(QLatin1String(script.name), text));
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
        game->turn().setActivePhase(3);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves a card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getLifeTotal();
    }

    static void setLife(Server_Player *player, int total)
    {
        GameEventStorage ges;
        player->changeLife(total - life(player), ges);
        ASSERT_EQ(life(player), total);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command, ResponseContainer &rc)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        return send(player, command, rc);
    }

    /// @p caster casts the instant @p name at @p target and resolves it.
    void castAt(Server_Player *caster, const QString &name, Server_Player *target)
    {
        Server_Card *spell = put(caster, name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameCommand aim;
        auto *arrow = aim.MutableExtension(Command_CreateArrow::ext);
        arrow->set_start_player_id(caster->getPlayerId());
        arrow->set_start_zone(ZoneNames::STACK);
        arrow->set_start_card_id(spell->getId());
        arrow->set_target_player_id(target->getPlayerId());
        ASSERT_EQ(send(caster, aim), Response::RespOk);
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ASSERT_EQ(send(caster, resolve), Response::RespOk);
        ASSERT_GT(shieldOn(target), 0);
    }

    int shieldOn(const Server_Player *player) const
    {
        return game->buffs().preventShieldOf(player->getPlayerId(), -1);
    }

    static Response::ResponseCode tap(Server_Player *player, const Server_Card *card, int ability, const char *choice)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_TapForMana::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(ability);
        if (*choice) {
            cmd->add_choice(choice);
        }
        return send(player, command);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoMana::ext);
        return send(player, command);
    }

    /// Pays for @p spell with the painful ability of each of @p lands.
    static Response::ResponseCode
    payWith(Server_Player *player, const Server_Card *spell, const QList<Server_Card *> &lands)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        for (const Server_Card *land : lands) {
            auto *source = cmd->add_sources();
            source->set_card_id(land->getId());
            source->set_ability_index(1);
            source->add_choice("W");
        }
        cmd->mutable_payment()->set_w(static_cast<int>(lands.size()));
        ResponseContainer rc(0);
        const Response::ResponseCode code = send(player, command, rc);
        const auto *reply = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        return code == Response::RespOk && !(reply && reply->paid()) ? Response::RespContextError : code;
    }

    static Response_PayCost::AutoTapPlan planFor(Server_Player *player, const Server_Card *spell)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PayCost::ext);
        cmd->set_card_id(spell->getId());
        cmd->set_preview(true);
        cmd->set_zone(ZoneNames::HAND);
        ResponseContainer rc(0);
        EXPECT_EQ(send(player, command, rc), Response::RespOk);
        const auto *reply = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        EXPECT_TRUE(reply && reply->has_auto_tap());
        return reply ? reply->auto_tap() : Response_PayCost::AutoTapPlan();
    }

    static QStringList warningsOf(const Response_PayCost::AutoTapPlan &plan)
    {
        QStringList out;
        for (const std::string &warning : plan.warnings()) {
            out.append(QString::fromStdString(warning));
        }
        return out;
    }
};

// ---- undo ----

TEST_F(PainlandUndoAutoTapTest, UndoTakesBackTheLifeMyShieldGaveMeEveryTime)
{
    Server_Card *land = put(players[0], "Test Wastes");
    castAt(players[0], "Test Glow", players[0]);
    for (int round = 0; round < 3; ++round) { // tapping again after the undo is the same tap again
        ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
        EXPECT_EQ(life(players[0]), 41) << "the damage is prevented and its life gained";
        EXPECT_EQ(shieldOn(players[0]), 2);
        ASSERT_EQ(undoMana(players[0]), Response::RespOk);
        EXPECT_FALSE(land->getTapped());
        EXPECT_EQ(life(players[0]), 40) << "round " << round;
        EXPECT_EQ(shieldOn(players[0]), 3);
    }
}

TEST_F(PainlandUndoAutoTapTest, UndoTakesBackTheLifeAnotherPlayersShieldGaveThem)
{
    Server_Card *land = put(players[0], "Test Wastes");
    castAt(players[1], "Test Glow", players[0]);
    ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 41);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(shieldOn(players[0]), 3);
}

// One tap is prevented (the other player gains), the next one hurts: neither change hides the other.
TEST_F(PainlandUndoAutoTapTest, UndoingAPaymentTakesBackEveryPainlandsChanges)
{
    const QList<Server_Card *> lands{put(players[0], "Test Wastes"), put(players[0], "Test Wastes")};
    for (const bool mine : {true, false}) {
        Server_Player *caster = players[mine ? 0 : 1];
        castAt(caster, "Test Small Glow", players[0]);
        Server_Card *spell = put(players[0], "Test WW", ZoneNames::STACK);
        for (int round = 0; round < 2; ++round) {
            ASSERT_EQ(payWith(players[0], spell, lands), Response::RespOk);
            EXPECT_EQ(life(players[0]), mine ? 40 : 39);
            EXPECT_EQ(life(players[1]), mine ? 40 : 41);
            EXPECT_EQ(shieldOn(players[0]), 0);
            ASSERT_EQ(undoMana(players[0]), Response::RespOk);
            EXPECT_EQ(life(players[0]), 40);
            EXPECT_EQ(life(players[1]), 40);
            EXPECT_EQ(shieldOn(players[0]), 1);
            EXPECT_FALSE(lands[0]->getTapped() || lands[1]->getTapped());
        }
        ASSERT_EQ(payWith(players[0], spell, lands), Response::RespOk); // uses the shield up for the next caster
        for (Server_Card *land : lands) {
            land->setTapped(false);
        }
        setLife(players[0], 40);
        setLife(players[1], 40);
    }
}

TEST_F(PainlandUndoAutoTapTest, UndoingAPaymentTakesBackOnlyGainedLife)
{
    const QList<Server_Card *> lands{put(players[0], "Test Wastes"), put(players[0], "Test Wastes")};
    castAt(players[0], "Test Glow", players[0]);
    Server_Card *spell = put(players[0], "Test WW", ZoneNames::STACK);
    ASSERT_EQ(payWith(players[0], spell, lands), Response::RespOk);
    EXPECT_EQ(life(players[0]), 42);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(shieldOn(players[0]), 3);
}

TEST_F(PainlandUndoAutoTapTest, APaymentThatIsRefusedChangesNoLife)
{
    const QList<Server_Card *> lands{put(players[0], "Test Wastes"), put(players[0], "Test Wastes")};
    castAt(players[1], "Test Glow", players[0]);
    Server_Card *spell = put(players[0], "Test WW", ZoneNames::STACK);
    lands[1]->setTapped(true);
    EXPECT_NE(payWith(players[0], spell, lands), Response::RespOk);
    EXPECT_FALSE(lands[0]->getTapped());
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(shieldOn(players[0]), 3);
}

TEST_F(PainlandUndoAutoTapTest, LifeLostSinceTheTapStaysLost)
{
    Server_Card *land = put(players[0], "Test Wastes");
    castAt(players[1], "Test Glow", players[0]);
    put(players[2], "Test Furnace");
    ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
    setLife(players[0], 33);
    setLife(players[1], 25);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 33);
    EXPECT_EQ(life(players[1]), 24);
}

TEST_F(PainlandUndoAutoTapTest, LifelinkAndDoublingAreUndoneOnce)
{
    Server_Card *land = put(players[0], "Test Wastes");
    put(players[0], "Test Furnace");
    ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
    EXPECT_EQ(life(players[0]), 38);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    put(players[0], "Test Sheen");
    ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
}

// A life total that can't change doesn't lose or gain anything, so there is nothing to give back; one that gets locked
// after the tap is still put back (undo is no gain).
TEST_F(PainlandUndoAutoTapTest, ALockedLifeTotalIsPutBackExactly)
{
    Server_Card *land = put(players[0], "Test Wastes");
    ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
    EXPECT_EQ(life(players[0]), 39);
    put(players[0], "Test Emperion");
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    castAt(players[0], "Test Small Glow", players[0]);
    for (int i = 0; i < 2; ++i) { // prevented with a gain that can't happen
        ASSERT_EQ(tap(players[0], land, 1, "W"), Response::RespOk);
        EXPECT_EQ(life(players[0]), 40);
        ASSERT_EQ(undoMana(players[0]), Response::RespOk);
        EXPECT_EQ(life(players[0]), 40);
    }
}

// Life paid as a cost is in the same record as the extra effect of the ability: both go back, each once.
TEST_F(PainlandUndoAutoTapTest, PaidLifeAndTheExtraEffectAreBothUndone)
{
    Server_Card *land = put(players[0], "Test Hatchery");
    put(players[1], "Test Bloodletter");
    game->turn().setActivePlayer(players[1]->getPlayerId());
    const auto counters = [land] {
        int total = 0;
        for (const int count : land->getCounters()) {
            total += count;
        }
        return total;
    };
    ASSERT_EQ(tap(players[0], land, 0, ""), Response::RespOk);
    EXPECT_EQ(life(players[0]), 38) << "1 life paid, doubled";
    EXPECT_EQ(counters(), 1);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(counters(), 0);
    EXPECT_FALSE(land->getTapped());
}

// ---- auto-tap ----

TEST_F(PainlandUndoAutoTapTest, ADoublerCountsForTheGuardAndTheWarning)
{
    put(players[0], "Test Wastes");
    put(players[1], "Test Furnace");
    const Server_Card *spell = put(players[0], "Test W", ZoneNames::HAND);
    setLife(players[0], 2);
    EXPECT_FALSE(planFor(players[0], spell).feasible()) << "the tap deals 2";
    setLife(players[0], 3);
    const auto plan = planFor(players[0], spell);
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.tap_life_loss(), 2);
    EXPECT_EQ(plan.steps(0).life_loss(), 2);
    EXPECT_EQ(warningsOf(plan), QStringList{QStringLiteral("Test Wastes deals 2 damage to you")});
}

TEST_F(PainlandUndoAutoTapTest, TheDamageOfATapTriggerIsDoubledToo)
{
    put(players[0], "Test Brass");
    put(players[1], "Test Furnace");
    const Server_Card *spell = put(players[0], "Test W", ZoneNames::HAND);
    setLife(players[0], 2);
    EXPECT_FALSE(planFor(players[0], spell).feasible());
    setLife(players[0], 3);
    EXPECT_EQ(planFor(players[0], spell).tap_life_loss(), 2);
}

TEST_F(PainlandUndoAutoTapTest, AShieldThatCoversThePlanKeepsItAndThePreviewUsesNothing)
{
    put(players[0], "Test Wastes");
    put(players[0], "Test Wastes");
    put(players[1], "Test Furnace");
    castAt(players[0], "Test Glow", players[0]);
    const Server_Card *spell = put(players[0], "Test WW", ZoneNames::HAND);
    setLife(players[0], 1);
    for (int i = 0; i < 2; ++i) {
        const auto plan = planFor(players[0], spell);
        ASSERT_TRUE(plan.feasible());
        EXPECT_EQ(plan.steps_size(), 2);
        EXPECT_EQ(plan.tap_life_loss(), 0);
        EXPECT_EQ(warningsOf(plan), QStringList{});
        EXPECT_EQ(shieldOn(players[0]), 3);
        EXPECT_EQ(life(players[0]), 1);
    }
}

TEST_F(PainlandUndoAutoTapTest, AFreeLandIsTappedBeforeOneThatSpendsTheShield)
{
    // The free land has more colors, so it would be the one to keep if spending the shield counted for nothing.
    const Server_Card *tower = put(players[0], "Test Tower");
    put(players[0], "Test Wastes");
    castAt(players[0], "Test Glow", players[0]);
    const Server_Card *one = put(players[0], "Test W", ZoneNames::HAND);
    const Server_Card *two = put(players[0], "Test WW", ZoneNames::HAND);
    const auto plan = planFor(players[0], one);
    ASSERT_TRUE(plan.feasible());
    ASSERT_EQ(plan.steps_size(), 1);
    EXPECT_EQ(static_cast<int>(plan.steps(0).card_id()), tower->getId());
    const auto both = planFor(players[0], two);
    ASSERT_TRUE(both.feasible()) << "the shielded land is still used when it is needed";
    EXPECT_EQ(both.steps_size(), 2);
    EXPECT_EQ(both.tap_life_loss(), 0);
}

TEST_F(PainlandUndoAutoTapTest, AShieldCountsOnlyForTheTapsItCovers)
{
    put(players[0], "Test Wastes");
    put(players[0], "Test Wastes");
    put(players[1], "Test Furnace");
    castAt(players[0], "Test Small Glow", players[0]);
    const Server_Card *one = put(players[0], "Test W", ZoneNames::HAND);
    const Server_Card *two = put(players[0], "Test WW", ZoneNames::HAND);
    setLife(players[0], 2);
    EXPECT_TRUE(planFor(players[0], one).feasible()) << "one tap is covered";
    EXPECT_FALSE(planFor(players[0], two).feasible()) << "the second tap deals 2";
    setLife(players[0], 3);
    auto plan = planFor(players[0], two);
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.tap_life_loss(), 2);
    EXPECT_EQ(plan.steps(0).life_loss() + plan.steps(1).life_loss(), 2);
    EXPECT_EQ(warningsOf(plan), QStringList{QStringLiteral("Test Wastes deals 2 damage to you")});
    // A cheaper way for the tap the shield doesn't cover is taken.
    put(players[0], "Test Life Land");
    plan = planFor(players[0], two);
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.tap_life_loss(), 1);
    EXPECT_EQ(warningsOf(plan), QStringList{QStringLiteral("Test Life Land costs 1 life")});
    setLife(players[0], 2);
    EXPECT_TRUE(planFor(players[0], two).feasible()) << "1 of 2 life";
}

TEST_F(PainlandUndoAutoTapTest, ALockedLifeTotalCanTakeTheDamage)
{
    put(players[0], "Test Wastes");
    const Server_Card *spell = put(players[0], "Test W", ZoneNames::HAND);
    setLife(players[0], 1);
    EXPECT_FALSE(planFor(players[0], spell).feasible());
    put(players[0], "Test Emperion");
    const auto plan = planFor(players[0], spell);
    ASSERT_TRUE(plan.feasible());
    EXPECT_EQ(plan.tap_life_loss(), 0);
}

// The server leaves a tap whose damage goes elsewhere to the player, so a plan with it could not be paid.
TEST_F(PainlandUndoAutoTapTest, ATapLeftToThePlayerIsNotPlanned)
{
    put(players[0], "Test Wastes");
    put(players[0], "Test Guard");
    const Server_Card *spell = put(players[0], "Test W", ZoneNames::HAND);
    const auto plan = planFor(players[0], spell);
    EXPECT_FALSE(plan.feasible());
    EXPECT_TRUE(plan.has_manual_only_sources());
}

} // namespace
