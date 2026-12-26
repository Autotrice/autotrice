// t5b-cont-conditions: the gate parameters of a Continuous static (Condition$, CheckSVar$/SVarCompare$,
// IsPresent$/PresentCompare$/PresentZone$) are owned by StaticCondition. A gate the condition parser can measure is
// not the line's blocker just because another part of the same line is refused, and a gate it cannot measure still
// names itself. Scripts are made-up cards; the shapes are the ones Forge cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Static\nManaCost:2\nTypes:Enchantment\n") + QString::fromUtf8(body);
    return CardScript::parse(text).faces.value(0);
}

QStringList reasonsOf(const char *body)
{
    const CardFace face = faceOf(body);
    return checkStaticLine(face, face.statics.value(0));
}

bool names(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QLatin1String(reason));
}
} // namespace

// A named condition the parser measures (PlayerTurn) is not the blocker of a keyword the server cannot grant.
TEST(T5ContConditionsTest, AMeasurableConditionIsNotTheBlockerOfAnUnreadKeyword)
{
    const QStringList reasons =
        reasonsOf("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ BogusKeyword | Condition$ PlayerTurn\n");
    EXPECT_TRUE(names(reasons, "keyword:BogusKeyword")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.Condition")) << reasons.join(',').toStdString();
}

// IsPresent$ with a zone the board lists is measurable, so neither it nor PresentZone$ is a blocker of the keyword.
TEST(T5ContConditionsTest, AMeasurablePresenceGateIsNotTheBlockerOfAnUnreadKeyword)
{
    const QStringList reasons = reasonsOf("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ BogusKeyword | "
                                          "IsPresent$ Lesson.YouOwn | PresentZone$ Graveyard\n");
    EXPECT_TRUE(names(reasons, "keyword:BogusKeyword")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.IsPresent")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.PresentZone")) << reasons.join(',').toStdString();
}

// A stack keyword grant parses its gate; a measurable CheckSVar$/SVarCompare$ is not the blocker of the keyword.
TEST(T5ContConditionsTest, AMeasurableSVarGateIsNotTheBlockerOfAnUnreadStackKeyword)
{
    const QStringList reasons =
        reasonsOf("S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Foretell | "
                  "CheckSVar$ X | SVarCompare$ EQ0 | Condition$ PlayerTurn\n"
                  "SVar:X:Count$ThisTurnCast_Card.YouCtrl\n");
    EXPECT_TRUE(names(reasons, "zone-keyword:Foretell")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.CheckSVar")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.SVarCompare")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.Condition")) << reasons.join(',').toStdString();
}

// A granted ability hosted in the graveyard is still read by the granted-abilities walk, which evaluates its gate:
// a measurable condition is not the blocker of the granted line's own reason.
TEST(T5ContConditionsTest, AMeasurableConditionOnAGraveyardHostedGrantIsNotTheBlocker)
{
    const QStringList reasons = reasonsOf("S:Mode$ Continuous | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
                                          "Affected$ Card.Self | Condition$ MaxSpeed | AddAbility$ Draw\n"
                                          "SVar:Draw:AB$ Draw | Cost$ 3 T | NumCards$ 1\n");
    EXPECT_TRUE(names(reasons, "static-param:Continuous.AddAbility.Draw")) << reasons.join(',').toStdString();
    EXPECT_FALSE(names(reasons, "static-param:Continuous.Condition")) << reasons.join(',').toStdString();
}

// A gate whose count the condition parser cannot read keeps naming itself.
TEST(T5ContConditionsTest, AGateTheConditionCannotMeasureKeepsItsReason)
{
    const QStringList reasons = reasonsOf(
        "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Trample | CheckSVar$ Missing | SVarCompare$ GE1\n");
    EXPECT_TRUE(names(reasons, "static-param:Continuous.CheckSVar")) << reasons.join(',').toStdString();
}

// No reader on the line evaluates the gate, so it stays a blocker even though the condition itself is readable.
// The hand-size reader reads the gate of a line it can run (#3756), but it refuses this line for its player.
TEST(T5ContConditionsTest, AGateNoReaderEvaluatesStaysManual)
{
    const QStringList read =
        reasonsOf("S:Mode$ Continuous | Affected$ You | RaiseMaxHandSize$ 1 | Condition$ PlayerTurn\n");
    EXPECT_TRUE(read.isEmpty()) << read.join(',').toStdString();
    const QStringList reasons =
        reasonsOf("S:Mode$ Continuous | Affected$ Creature | RaiseMaxHandSize$ 1 | Condition$ PlayerTurn\n");
    EXPECT_TRUE(names(reasons, "static-param:Continuous.Condition")) << reasons.join(',').toStdString();
}

// A fully readable gate on a runnable line reports nothing.
TEST(T5ContConditionsTest, AMeasurableGateOnARunnableGrantReportsNothing)
{
    const QStringList reasons = reasonsOf("S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Trample | "
                                          "IsPresent$ Creature.YouCtrl | PresentCompare$ GE1\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}
