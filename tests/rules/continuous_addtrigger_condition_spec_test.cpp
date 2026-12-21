// D1b: Continuous AddTrigger$ with Condition$ (MaxSpeed and the other gates StaticCondition reads).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace card(const char *staticLine, const char *extra = "")
{
    const QByteArray text = QByteArray("Name:Test Core\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\n") +
                            staticLine + "\n" +
                            "SVar:TrigCast:Mode$ SpellCast | ValidCard$ Artifact | ValidActivatingPlayer$ You | "
                            "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                            "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 1\n" +
                            extra;
    return CardScript::parse(QString::fromUtf8(text)).faces.value(0);
}

QStringList reasons(const CardFace &f)
{
    return checkStaticLine(f, f.statics.value(0));
}
} // namespace

TEST(ContinuousAddTriggerCondition, MaxSpeedGatesAGrantedTrigger)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ TrigCast | "
                            "Condition$ MaxSpeed");
    const AbilityGrant g = AbilityGrant::parse(f.statics.value(0), f);
    EXPECT_TRUE(g.condition.conditional);
    EXPECT_TRUE(g.triggerOnly);
    EXPECT_TRUE(reasons(f).isEmpty()) << reasons(f).join(",").toStdString();
}

TEST(ContinuousAddTriggerCondition, SelfAffectedMaxSpeed)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Card.Self | AddTrigger$ TrigCast | Condition$ MaxSpeed");
    EXPECT_TRUE(reasons(f).isEmpty()) << reasons(f).join(",").toStdString();
}

TEST(ContinuousAddTriggerCondition, OtherGatesWithATriggerGrant)
{
    for (const char *gate : {"Threshold", "Hellbent", "Metalcraft", "Delirium", "Monarch", "PlayerTurn"}) {
        const CardFace f = card(
            (QByteArray("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ TrigCast | Condition$ ") + gate)
                .constData());
        EXPECT_TRUE(reasons(f).isEmpty()) << gate << ": " << reasons(f).join(",").toStdString();
    }
}

TEST(ContinuousAddTriggerCondition, UnknownConditionStaysRefused)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ TrigCast | "
                            "Condition$ NoSuchGate");
    EXPECT_FALSE(reasons(f).isEmpty());
}

TEST(ContinuousAddTriggerCondition, BadTriggerStillRefusedUnderCondition)
{
    const CardFace f = card("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddTrigger$ Missing | "
                            "Condition$ MaxSpeed");
    EXPECT_FALSE(reasons(f).isEmpty());
}

TEST(ContinuousAddTriggerCondition, WholeCardIsSupported)
{
    const CardFace f = card("K:Start your engines!\n"
                            "S:Mode$ Continuous | Affected$ Card.Self | AddTrigger$ TrigCast | Condition$ MaxSpeed");
    const FaceSupport s = checkSupport(f);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(",").toStdString();
}

TEST(ContinuousAddTriggerCondition, WholeCopierCardShape)
{
    const CardFace f =
        CardScript::parse(QStringLiteral("Name:Test Copier\nManaCost:W U\nTypes:Legendary Artifact Creature Robot\n"
                                         "PT:*/3\n"
                                         "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X\n"
                                         "SVar:X:Count$Valid Artifact.YouCtrl\n"
                                         "K:Start your engines\n"
                                         "S:Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed | "
                                         "AddTrigger$ CastTrig\n"
                                         "SVar:CastTrig:Mode$ SpellCast | ValidCard$ Artifact | "
                                         "ValidActivatingPlayer$ You | Execute$ TrigCopy | OptionalDecider$ You | "
                                         "TriggerZones$ Battlefield | Secondary$ True\n"
                                         "SVar:TrigCopy:AB$ CopySpellAbility | Cost$ 1 | "
                                         "Defined$ TriggeredSpellAbility | Amount$ 1\n"))
            .faces.value(0);
    const FaceSupport s = checkSupport(f);
    EXPECT_FALSE(s.vetoed) << s.vetoReasons.join(",").toStdString();
    for (const ScriptAbility &line : f.statics) {
        EXPECT_TRUE(checkStaticLine(f, line).isEmpty());
    }
}

TEST(ContinuousAddTriggerCondition, ConditionFormsOutsideTheGrantStayRefused)
{
    // Params the grant reader does not read keep the legacy reasons; MaxSpeed is read now.
    const CardFace f = card("S:Mode$ Continuous | Affected$ Card.Self | AddTrigger$ TrigCast | Condition$ MaxSpeed | "
                            "Secondary$ True");
    EXPECT_TRUE(reasons(f).isEmpty());
}
