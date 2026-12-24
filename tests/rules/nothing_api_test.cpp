#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(NothingApi, NoOpLinkIsSupported)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Charm | Choices$ DBA,DBB | CharmNum$ 1"));
    face.svars.insert("DBA", "DB$ Nothing | SpellDescription$ Do nothing.");
    face.svars.insert("DBB", "DB$ Draw | NumCards$ 1 | Defined$ You");
    const FaceSupport s = checkSupport(face);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(NothingApi, NothingBeforeBranchAndConditionGateIsSupportedAndSideParamsRejected)
{
    CardFace chainFace;
    chainFace.abilities.append(ScriptAbility::parse("SP$ Nothing | SubAbility$ DBCheck"));
    chainFace.svars.insert("DBCheck", "DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                                      "TrueSubAbility$ DBGain | FalseSubAbility$ DBLose");
    chainFace.svars.insert("X", "Count$Valid Creature.YouCtrl");
    chainFace.svars.insert("DBGain", "DB$ GainLife | LifeAmount$ 3");
    chainFace.svars.insert("DBLose", "DB$ LoseLife | Defined$ You | LifeAmount$ 1");
    const FaceSupport cs = checkSupport(chainFace);
    ASSERT_EQ(cs.abilities.size(), 1);
    EXPECT_TRUE(cs.abilities[0].supported) << cs.abilities[0].reasons.join(", ").toStdString();

    CardFace gateFace;
    gateFace.abilities.append(ScriptAbility::parse("SP$ Nothing | SubAbility$ DBGated"));
    gateFace.svars.insert("DBGated", "DB$ GainLife | LifeAmount$ 2 | ConditionPresent$ Creature.YouCtrl");
    const FaceSupport gs = checkSupport(gateFace);
    ASSERT_EQ(gs.abilities.size(), 1);
    EXPECT_TRUE(gs.abilities[0].supported) << gs.abilities[0].reasons.join(", ").toStdString();

    // The card a no-op names is never acted on, so Defined$ is read as harmless; an unknown parameter still
    // stays manual.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Nothing | Defined$ You")).isEmpty());
    for (const char *bad : {"DB$ Nothing | RememberObjects$ Card.Self", "DB$ Nothing | MysteryParam$ 1"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(bad)).isEmpty()) << bad;
    }
}
