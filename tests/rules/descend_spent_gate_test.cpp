/** @file descend_spent_gate_test.cpp
 *  @brief Parse-level checks for `ValidPlayer$ You.descended` on Mode$ Phase and
 *  `CheckSVar$ CastSA>Count$Adamant_N...`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const QString kEndStep = QStringLiteral("Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | Execute$ X");

} // namespace

TEST(DescendSpentGate, YouDescendedOnAPhaseTriggerIsAGatedYouTrigger)
{
    const TriggerSpec spec = specOf(kEndStep + " | ValidPlayer$ You.descended");
    EXPECT_TRUE(spec.phaseReady);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(spec.gate.conditional);
    EXPECT_TRUE(spec.gate.isSupported());
    EXPECT_TRUE(spec.gate.unmeasurable({}, false).isEmpty())
        << spec.gate.unmeasurable({}, false).join(",").toStdString();
    // Plain "You" has no gate.
    EXPECT_FALSE(specOf(kEndStep + " | ValidPlayer$ You").gate.conditional);
}

TEST(DescendSpentGate, DescendedWithAGateOfItsOwnOrOtherFormsStaysRefused)
{
    for (const char *extra :
         {" | ValidPlayer$ You.descended | IsPresent$ Creature.YouCtrl",
          " | ValidPlayer$ You.descended | CheckSVar$ X | SVarCompare$ GE1",
          " | ValidPlayer$ You.descended | Condition$ Threshold", " | ValidPlayer$ You.descended | Delirium$ True",
          " | ValidPlayer$ You.descended | LifeTotal$ You | LifeAmount$ GE10", " | ValidPlayer$ Opponent.descended",
          " | ValidPlayer$ Player.descended", " | ValidPlayer$ You.descended+Foo"}) {
        const TriggerSpec spec = specOf(kEndStep + QString::fromLatin1(extra));
        EXPECT_FALSE(spec.phaseReady) << extra;
        EXPECT_FALSE(spec.unsupported.isEmpty()) << extra;
    }
    // Another trigger mode keeps it refused.
    const TriggerSpec other =
        specOf("Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | ValidPlayer$ You.descended");
    EXPECT_FALSE(other.unsupported.isEmpty());
}

TEST(DescendSpentGate, AdamantWithAMinimumParses)
{
    for (const char *text : {"CastSA>Count$Adamant_2.White.2.0", "CastSA>Count$Adamant_1.Colorless.1.0",
                             "CastSA>Count$Adamant_1.Colorless.0.1", "CastSA>Count$Adamant_3.Green.2.0"}) {
        EXPECT_TRUE(CountExpr::parse(QString::fromLatin1(text), {}).isSupported()) << text;
    }
}

TEST(DescendSpentGate, CastSaAndAdamantFormsAreReadAndBadFormsRefused)
{
    // CastSA reads the same counts as a bare Count$ (xPaid, Adamant.<Color> with the default minimum of three), and
    // Adamant_<N> is read with or without the CastSA> prefix (count_expr.cpp).
    for (const char *text : {"CastSA>Count$xPaid", "CastSA>Count$Adamant.White.2.0", "Count$Adamant_2.White.2.0"}) {
        EXPECT_TRUE(CountExpr::parse(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    for (const char *text :
         {"CastSA>Count$Adamant_2.White", "CastSA>Count$Adamant_0.White.2.0", "CastSA>Count$Adamant_x.White.2.0",
          "CastSA>Count$Adamant_2.Purple.2.0", "CastSA>Count$Adamant_2.White.2.0.1"}) {
        EXPECT_FALSE(CountExpr::parse(QString::fromLatin1(text), {}).isSupported()) << text;
    }
}

TEST(DescendSpentGate, AdamantGateOnEnterAndCastTriggersIsSupported)
{
    const TriggerSpec enters = specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                      "CheckSVar$ CastSA>Count$Adamant_2.White.2.0 | "
                                      "ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(enters.unsupported.isEmpty()) << enters.unsupported.join(",").toStdString();
    EXPECT_TRUE(enters.gate.isSupported());
    EXPECT_TRUE(enters.gate.unmeasurable({}, false).isEmpty())
        << enters.gate.unmeasurable({}, false).join(",").toStdString();
    const TriggerSpec cast = specOf("Mode$ SpellCast | ValidCard$ Card.Self | "
                                    "CheckSVar$ CastSA>Count$Adamant_1.Colorless.0.1 | Execute$ X");
    EXPECT_TRUE(cast.gate.isSupported());
    const TriggerSpec paid = specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                    "CheckSVar$ CastSA>Count$xPaid | ValidCard$ Card.Self | Execute$ X");
    // xPaid is the X the server records when it charges the cost, so the gate is measurable too.
    EXPECT_TRUE(paid.gate.unmeasurable({}, false).isEmpty())
        << paid.gate.unmeasurable({}, false).join(",").toStdString();
}

TEST(DescendSpentGate, DescendedCountParses)
{
    EXPECT_TRUE(CountExpr::parse(QStringLiteral("Count$Descended.1.0"), {}).isSupported());
}
