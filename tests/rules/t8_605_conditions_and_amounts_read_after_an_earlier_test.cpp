// t8-605: conditions and amounts read after an earlier effect. Scripts are made-up cards or copies of the shapes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_facts.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

QStringList triggerReasons(const char *text)
{
    QStringList out;
    for (const AbilitySupport &a : supportOf(text).abilities) {
        for (const QString &r : a.reasons) {
            out << a.source + QStringLiteral("=") + r;
        }
    }
    return out;
}
} // namespace

// Draw, then a gated WinsGame, then an ungated ChangeZone that reads nothing the WinsGame wrote.
TEST(T8605AfterEarlierTest, FblthpShapeIsReadable)
{
    const QStringList reasons = triggerReasons(
        "Name:Test Fblthp\nManaCost:1 U\nTypes:Legendary Creature Homunculus\nPT:1/1\n"
        "T:Mode$ DamageAll | ValidTarget$ Opponent | CombatDamage$ True | TriggerZones$ Battlefield | Execute$ "
        "TrigDraw | "
        "PlayerTurn$ True\n"
        "SVar:TrigDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBWinGame\n"
        "SVar:DBWinGame:DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0 | SubAbility$ "
        "DBChangeZone\n"
        "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Battlefield | Destination$ Library | Shuffle$ True | Defined$ "
        "Self\n"
        "SVar:X:Count$ValidLibrary Card.YouOwn\n");
    EXPECT_TRUE(reasons.isEmpty());
}

// A tail that reads the guarded link's remembered cards is not independent of it (rule 4), but one that only moves
// them does nothing when the guard skips the link (t8-667, Jace, Vryn's Prodigy); see t8_667's rules test.
TEST(T8605AfterEarlierTest, ATailThatOnlyMovesTheGuardedLinksRememberedCardsIsRead)
{
    const QStringList jace = triggerReasons(
        "Name:Jace\nManaCost:1 U\nTypes:Legendary Creature Human Wizard\nPT:0/2\n"
        "A:AB$ Draw | Cost$ T | NumCards$ 1 | SubAbility$ DBDiscard\n"
        "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBExile\n"
        "SVar:DBExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | "
        "ConditionCheckSVar$ X | ConditionSVarCompare$ GE5 | SubAbility$ DBReturn\n"
        "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
        "Transformed$ True | ForgetOtherRemembered$ True | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:X:Count$ValidGraveyard Card.YouOwn\n");
    EXPECT_FALSE(jace.contains(QStringLiteral("A:0=condition:after-draw"))) << jace.join(' ').toStdString();
}

// Review: an ungated tail whose selector or amount reads what the guarded link wrote is not independent.
TEST(T8605AfterEarlierTest, IndependentTailComparesWhatTheTailReads)
{
    using linkfacts::Writes;
    const auto guardedOf = [](const char *line) { return ScriptAbility::parse(QString::fromLatin1(line)); };
    const ScriptAbility tap = guardedOf("DB$ Tap | Defined$ Self");
    const ScriptAbility counter = guardedOf("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1");
    const ScriptAbility draw = guardedOf("DB$ Draw | NumCards$ 1");
    EXPECT_FALSE(Writes::independentTail(tap, guardedOf("DB$ UntapAll | ValidCards$ Permanent.YouCtrl+tapped")));
    EXPECT_FALSE(Writes::independentTail(
        counter, guardedOf("DB$ PumpAll | ValidCards$ Creature.counters_GE1_P1P1 | NumAtt$ 1")));
    EXPECT_FALSE(Writes::independentTail(
        draw, guardedOf("DB$ ChangeZoneAll | ChangeType$ Card.cmcEQX | Origin$ Hand | Destination$ Exile")));
    EXPECT_FALSE(Writes::independentTail(draw, guardedOf("DB$ Investigate | Num$ X")));
    EXPECT_FALSE(
        Writes::independentTail(draw, guardedOf("DB$ Pump | Defined$ Self | NumAtt$ 1 | OptionalDecider$ You")));
    EXPECT_TRUE(
        Writes::independentTail(guardedOf("DB$ GainLife | LifeAmount$ 1"), guardedOf("DB$ Draw | NumCards$ 1")));
}
