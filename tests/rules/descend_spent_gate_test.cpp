/** @file descend_spent_gate_test.cpp
 *  @brief Parse-level checks for `ValidPlayer$ You.descended` on Mode$ Phase and
 *  `CheckSVar$ CastSA>Count$Adamant_N...`.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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
    for (const char *extra : {" | ValidPlayer$ You.descended | IsPresent$ Creature.YouCtrl",
                              " | ValidPlayer$ You.descended | CheckSVar$ X | SVarCompare$ GE1",
                              " | ValidPlayer$ You.descended | Condition$ Threshold",
                              " | ValidPlayer$ You.descended | Delirium$ True",
                              " | ValidPlayer$ You.descended | LifeTotal$ You | LifeAmount$ GE10",
                              " | ValidPlayer$ Opponent.descended", " | ValidPlayer$ Player.descended",
                              " | ValidPlayer$ You.descended+Foo"}) {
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

TEST(DescendSpentGate, CastSaIsOnlyAcceptedForAdamantAndBadFormsAreRefused)
{
    for (const char *text :
         {"CastSA>Count$Adamant_2.White", "CastSA>Count$Adamant_0.White.2.0", "CastSA>Count$Adamant_x.White.2.0",
          "CastSA>Count$Adamant_2.Purple.2.0", "CastSA>Count$Adamant_2.White.2.0.1", "CastSA>Count$xPaid"}) {
        EXPECT_FALSE(CountExpr::parse(QString::fromLatin1(text), {}).isSupported()) << text;
    }
    // The dot/underscore spellings parse now; the plain xPaid count still does.
    for (const char *text : {"Count$xPaid", "CastSA>Count$Adamant.White.2.0", "Count$Adamant_2.White.2.0"}) {
        EXPECT_TRUE(CountExpr::parse(QString::fromLatin1(text), {}).isSupported()) << text;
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
}

// #2307: Plumb the Forbidden's copy trigger (the real script's T: line). Its X is the creatures sacrificed
// (`Sac<X/Creature>`), which the server never records, so the gate would read unknown and fail open, offering the
// copy when no creature was sacrificed. The gate is refused and the trigger stays manual.
TEST(DescendSpentGate, CastSaXPaidGateKeepsTheTriggerManual)
{
    const CardFace face =
        CardScript::parse(
            QStringLiteral(
                "Name:Plumb the Forbidden\nManaCost:1 B\nTypes:Instant\n"
                "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigCopy | CheckSVar$ CastSA>Count$xPaid | "
                "TriggerDescription$ As an additional cost to cast this spell, you may sacrifice one or more "
                "creatures. When you do, copy this spell for each creature sacrificed this way.\n"
                "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Amount$ X\n"
                "A:SP$ Draw | Cost$ 1 B Sac<X/Creature> | SubAbility$ DBLoseLife | CostDesc$ | SpellDescription$ "
                "You draw a card and you lose 1 life.\n"
                "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ 1\nSVar:X:Count$xPaid\n"))
            .faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    const TriggerSpec plumb = TriggerSpec::parse(face.triggers[0]);
    EXPECT_TRUE(plumb.gate.unmeasurable(face.svars, false).contains(QStringLiteral("count:CastSA>xPaid")))
        << plumb.gate.unmeasurable(face.svars, false).join(",").toStdString();
    const FaceSupport support = checkSupport(face);
    const AbilitySupport *trigger = nullptr;
    for (const AbilitySupport &line : support.abilities) {
        if (line.source == QLatin1String("T:0")) {
            trigger = &line;
        }
    }
    ASSERT_NE(trigger, nullptr);
    EXPECT_FALSE(trigger->supported);
    EXPECT_TRUE(trigger->reasons.contains(QStringLiteral("count:CastSA>xPaid")))
        << trigger->reasons.join(",").toStdString();
    // The same gate on an enter trigger, and through a named SVar, is refused too.
    const TriggerSpec enters = specOf("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                      "CheckSVar$ CastSA>Count$xPaid | ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(enters.gate.unmeasurable({}, false).contains(QStringLiteral("count:CastSA>xPaid")));
    EXPECT_FALSE(CountExpr::parse(QStringLiteral("Y"), {{QStringLiteral("Y"), QStringLiteral("CastSA>Count$xPaid")}})
                     .isSupported());
}

TEST(DescendSpentGate, DescendedCountParses)
{
    EXPECT_TRUE(CountExpr::parse(QStringLiteral("Count$Descended.1.0"), {}).isSupported());
}
