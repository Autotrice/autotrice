/** @file t8_692_attack_and_block_restrictions_spec_test.cpp
 *  @brief t8-692: attack and block restriction statics.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <optional>

using namespace rules;

namespace
{
const char *k_angelic_arbiter = R"CARD(Name:Angelic Arbiter
ManaCost:5 W W
Types:Creature Angel
PT:5/6
K:Flying
S:Mode$ CantAttack | ValidCard$ Creature.ControlledBy Opponent.castSpellThisTurn | Description$ Each opponent who cast a spell this turn can't attack with creatures.
S:Mode$ CantBeCast | ValidCard$ Card | Caster$ Opponent.attackedWithCreaturesThisTurn | Description$ Each opponent who attacked with a creature this turn can't cast spells.
Oracle:Flying\nEach opponent who cast a spell this turn can't attack with creatures.\nEach opponent who attacked with a creature this turn can't cast spells.)CARD";
const char *k_medomai_the_ageless = R"CARD(Name:Medomai the Ageless
ManaCost:4 W U
Types:Legendary Creature Sphinx
PT:4/4
K:Flying
S:Mode$ CantAttack | ValidCard$ Card.Self | Condition$ ExtraTurn | Description$ CARDNAME can't attack during extra turns.
T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | Execute$ TrigAddTurn | TriggerZones$ Battlefield | TriggerDescription$ Whenever CARDNAME deals combat damage to a player, take an extra turn after this one.
SVar:TrigAddTurn:DB$ AddTurn | NumTurns$ 1
SVar:MustBeBlocked:True
Oracle:Flying\nWhenever Medomai the Ageless deals combat damage to a player, take an extra turn after this one.\nMedomai the Ageless can't attack during extra turns.)CARD";
const char *k_pramikon_sky_rampart = R"CARD(Name:Pramikon, Sky Rampart
ManaCost:U R W
Types:Legendary Creature Wall
PT:1/5
K:Flying
K:Defender
K:ETBReplacement:Other:ChooseDirection
SVar:ChooseDirection:DB$ ChooseDirection | SpellDescription$ As CARDNAME enters, choose left or right.
S:Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True | Description$ Each player may attack only the nearest opponent in the chosen direction and planeswalkers controller by that opponent.
AI:RemoveDeck:Random
Oracle:Flying, defender\nAs Pramikon, Sky Rampart enters, choose left or right.\nEach player may attack only the nearest opponent in the chosen direction and planeswalkers controlled by that opponent.)CARD";
const char *k_sirens_call = R"CARD(Name:Siren's Call
ManaCost:U
Types:Instant
A:SP$ Effect | StaticAbilities$ MustAttack | ActivationPhases$ Upkeep->BeginCombat | ActivationFirstCombat$ True | OpponentTurn$ True | SpellDescription$ Cast this spell only during an opponent's turn, before attackers are declared.,,,,,,Creatures the active player controls attack this turn if able.,,,,,,At the beginning of the next end step, destroy all non-Wall creatures that player controls that didn't attack this turn. Ignore this effect for each creature the player didn't control continuously since the beginning of the turn. | SubAbility$ DestroyPacifist
SVar:MustAttack:Mode$ MustAttack | AffectedZone$ Battlefield | ValidCreature$ Creature.ActivePlayerCtrl | Description$ Creatures the active player controls attack this turn if able.
SVar:DestroyPacifist:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | Execute$ TrigDestroy | StackDescription$ None | TriggerDescription$ At the beginning of the next end step, destroy all non-Wall creatures that player controls that didn't attack this turn.
SVar:TrigDestroy:DB$ DestroyAll | ValidCards$ Creature.ActivePlayerCtrl+!attackedThisTurn+nonWall+!firstTurnControlled
AI:RemoveDeck:All
AI:RemoveDeck:Random
Oracle:Cast this spell only during an opponent's turn, before attackers are declared.\nCreatures the active player controls attack this turn if able.\nAt the beginning of the next end step, destroy all non-Wall creatures that player controls that didn't attack this turn. Ignore this effect for each creature the player didn't control continuously since the beginning of the turn.)CARD";

bool vetoed(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromUtf8(text)).faces[0]).vetoed;
}

Match gate(const std::optional<bool> &extra)
{
    const CombatRestriction r = CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self | Condition$ ExtraTurn | Description$ x")));
    EXPECT_TRUE(r.isSupported()) << r.reasons.join(';').toStdString();
    BoardView board;
    board.isExtraTurn = extra;
    return r.condition.evaluate(r.condition.measure(board, {}));
}
} // namespace

TEST(T8_692, CantAttackGatedOnExtraTurn)
{
    EXPECT_EQ(gate(true), Match::Yes);
    EXPECT_EQ(gate(false), Match::No);
    EXPECT_EQ(gate(std::nullopt), Match::Unknown); // no game running: stays manual, never "regular turn"
}

TEST(T8_692, CardsWithReadableRestrictionsAreNotVetoed)
{
    EXPECT_FALSE(vetoed(k_medomai_the_ageless));
    EXPECT_FALSE(vetoed(k_angelic_arbiter));
    EXPECT_FALSE(vetoed(k_sirens_call));
}

TEST(T8_692, ChosenDirectionIsReadWhenThePermanentChoosesAsItEnters)
{
    EXPECT_FALSE(vetoed(k_pramikon_sky_rampart));
}
