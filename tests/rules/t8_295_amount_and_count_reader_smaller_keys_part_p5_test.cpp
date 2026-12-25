// TRAIN-T8-295-AMOUNT-AND-COUNT-READER-SMALLER-KEYS-PART-P5: Focused slice tests
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <string>

using namespace rules;

namespace
{
/// Empty when every ability of the face is supported, else the reasons joined (so a failure names them).
std::string refusals(const std::string &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromStdString(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return "no abilities";
    }
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            out << a.reasons;
            if (a.reasons.isEmpty()) {
                out << QStringLiteral("unsupported");
            }
        }
    }
    return out.join(QLatin1Char(',')).toStdString();
}
} // namespace

TEST(T8295P5Test, DrawGatedByCountersRemovedThisTurn)
{
    EXPECT_EQ("", refusals("Name:T1\nManaCost:U R\nTypes:Artifact\n"
                           "A:AB$ Draw | Cost$ T | CheckSVar$ Count$CountersRemovedThisTurn ENERGY You | "
                           "SVarCompare$ GE4\n"));
}

TEST(T8295P5Test, EffectGatedByOddEvenCompare)
{
    EXPECT_EQ("", refusals("Name:T2\nManaCost:3 R\nTypes:Enchantment\n"
                           "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | Execute$ TrigCount\n"
                           "SVar:TrigCount:DB$ Effect | StaticAbilities$ STPump | ConditionCheckSVar$ X | "
                           "ConditionSVarCompare$ M21 | SubAbility$ DBEffect\n"
                           "SVar:DBEffect:DB$ Effect | StaticAbilities$ STCurse | ConditionCheckSVar$ X | "
                           "ConditionSVarCompare$ M20\n"
                           "SVar:STPump:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.Red | "
                           "AddPower$ 1 | AddToughness$ 1\n"
                           "SVar:STCurse:Mode$ Continuous | AffectedZone$ Battlefield | Affected$ Creature.Red | "
                           "AddPower$ -1 | AddToughness$ -1\n"
                           "SVar:X:Count$Valid Permanent\n"));
}

TEST(T8295P5Test, GainLifeGatedByStoredCount)
{
    EXPECT_EQ("", refusals("Name:T3\nManaCost:1 G\nTypes:Instant\n"
                           "A:SP$ Mill | NumCards$ 4 | Defined$ You | SubAbility$ DBGain\n"
                           "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionCheckSVar$ X | "
                           "ConditionSVarCompare$ EQ1\n"
                           "SVar:X:Count$YouCastThisGame\n"));
}

// Still manual: a Mana ability with a chained sub-ability and a command-zone count has no server path.
TEST(T8295P5Test, ManaGatedByCommandZoneCountStaysRefused)
{
    EXPECT_NE("", refusals("Name:T4\nManaCost:1 R W\nTypes:Legendary Creature Pegasus\nPT:2/2\n"
                           "A:AB$ Mana | Cost$ T | ConditionCheckSVar$ RDC | ConditionSVarCompare$ GE5 | "
                           "Produced$ W U B R G | SubAbility$ DBDraw\n"
                           "SVar:DBDraw:DB$ Draw | ConditionCheckSVar$ RDC | ConditionSVarCompare$ GE5\n"
                           "SVar:RDC:Count$ValidCommand Effect.YouCtrl+namedCoolness Badge\n"));
}

// Still manual: random instant/sorcery copies (Vanguard) are not run by the Play handler.
TEST(T8295P5Test, PlayRandomCopiesWithChoiceNumStaysRefused)
{
    EXPECT_NE("", refusals("Name:T5\nManaCost:no cost\nTypes:Creature Bear\nPT:1/1\n"
                           "A:AB$ Play | Cost$ 3 Discard<1/Card> | AnySupportedCard$ Instant | RandomCopied$ True | "
                           "RandomNum$ 3 | ChoiceNum$ 1 | CopyCard$ True | WithoutManaCost$ True\n"));
}

TEST(T8295P5Test, ModCompareReadsOddAndEven)
{
    ConditionCompare odd;
    ConditionCompare even;
    ASSERT_TRUE(ConditionCompare::parse(QStringLiteral("M21"), odd));
    ASSERT_TRUE(ConditionCompare::parse(QStringLiteral("M20"), even));
    EXPECT_TRUE(odd.operandSVar.isEmpty());
    for (int n = 0; n < 7; ++n) {
        EXPECT_EQ(n % 2 == 1, odd.test(n, odd.value)) << n;
        EXPECT_EQ(n % 2 == 0, even.test(n, even.value)) << n;
    }
    ConditionCompare bad;
    EXPECT_FALSE(ConditionCompare::parse(QStringLiteral("M22"), bad)); // remainder must be below the modulus
    EXPECT_FALSE(ConditionCompare::parse(QStringLiteral("M01"), bad));
}
