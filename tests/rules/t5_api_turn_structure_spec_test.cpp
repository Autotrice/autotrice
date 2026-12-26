// T5B-API-TURN-STRUCTURE: the turn-structure APIs. EndOfTurn arms an end-step duty, EndCombatPhase ends combat,
// ReverseTurnOrder flips the turn order, and AddPhase knows the `Beginning` and `End of Turn` phase names.
// ControlPlayer is read (T8-724) but stays manual until a client can play the controlled turn; ControlSpell is read
// since T8-494 (taking control of a spell on the stack). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability read")} : support.abilities[0].reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsFor(ability, extra).isEmpty();
}
} // namespace

TEST(T5ApiTurnStructure, EndOfTurnArmsAnEndStepDuty)
{
    EXPECT_TRUE(supported("EndOfTurn | Defined$ Self | AtEOT$ Sacrifice"));
    EXPECT_TRUE(supported("EndOfTurn | Defined$ Targeted | AtEOT$ Exile"));
    EXPECT_TRUE(supported("EndOfTurn | Defined$ Remembered | AtEOT$ Destroy"));
    // A duty runner action it knows: #2409 added the return to hand, but a library destination is still manual.
    EXPECT_TRUE(supported("EndOfTurn | Defined$ Self | AtEOT$ Hand"));
    EXPECT_FALSE(reasonsFor("EndOfTurn | Defined$ Self | AtEOT$ Library").isEmpty());
    // Nothing to do at the end step.
    EXPECT_FALSE(reasonsFor("EndOfTurn | Defined$ Self").isEmpty());
    // The activation count (Dragon Whelp's fourth activation) is read since T8-350; a compare it can't read is not.
    EXPECT_TRUE(supported("EndOfTurn | Defined$ Self | AtEOT$ Sacrifice | ConditionActivationLimit$ GE4"));
    EXPECT_FALSE(
        reasonsFor("EndOfTurn | Defined$ Self | AtEOT$ Sacrifice | ConditionActivationLimit$ Bogus").isEmpty());
}

TEST(T5ApiTurnStructure, EndCombatPhaseReadsItsPhaseGate)
{
    EXPECT_TRUE(supported("EndCombatPhase"));
    EXPECT_TRUE(supported("EndCombatPhase | ConditionPhases$ BeginCombat->EndCombat"));
    EXPECT_TRUE(supported("EndCombatPhase | ConditionPhases$ DeclareAttackers,DeclareBlockers | Optional$ True"));
    EXPECT_FALSE(reasonsFor("EndCombatPhase | ConditionPhases$ Bogus").isEmpty());
}

TEST(T5ApiTurnStructure, ReverseTurnOrderTakesNoParameters)
{
    EXPECT_TRUE(supported("ReverseTurnOrder | Cost$ T Exile<1/CARDNAME>"));
    EXPECT_FALSE(reasonsFor("ReverseTurnOrder | Defined$ You").isEmpty());
}

TEST(T5ApiTurnStructure, AddPhaseKnowsTheBeginningAndEndOfTurnPhases)
{
    EXPECT_TRUE(supported("AddPhase | ExtraPhase$ Beginning"));
    EXPECT_TRUE(supported("AddPhase | ExtraPhase$ End of Turn"));
    // An extra end step after the end step begins as the turn is passed (Y'shtola Rhul).
    EXPECT_TRUE(reasonsFor("AddPhase | ExtraPhase$ End of Turn | AfterPhase$ End of Turn").isEmpty());
    EXPECT_FALSE(reasonsFor("AddPhase | ExtraPhase$ Bogus").isEmpty());
}

TEST(T5ApiTurnStructure, ControlPlayerAndControlSpellAreRead)
{
    // T8-724: the server runs the targeted form, and only the missing client keeps it manual. A chosen controller or a
    // Defined$ player has a reason of its own.
    EXPECT_EQ(reasonsFor("ControlPlayer | ValidTgts$ Player"), QStringList{"controlPlayer:no-client"});
    EXPECT_GT(reasonsFor("ControlPlayer | ValidTgts$ Player | Controller$ ChosenPlayer").size(), 1);
    EXPECT_GT(reasonsFor("ControlPlayer | Defined$ Player.IsRemembered").size(), 1);
    // T8-494 reads ControlSpell: the spell's controller is the player whose stack zone holds it.
    EXPECT_TRUE(reasonsFor("ControlSpell | ValidTgts$ Card | TargetType$ Spell | Mode$ Gain").isEmpty());
    EXPECT_FALSE(reasonsFor("ControlSpell | Mode$ Gain").isEmpty()) << "no target and no Defined$";
}
