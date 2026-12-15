// D2: Continuous AddAbility and grants:staticAbilities: D2: Continuous AddAbility and grants:staticAbilities
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>

using namespace rules;

namespace
{
AnimateSpec animate(const char *staticLine)
{
    return AnimateSpec::parse(ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | Types$ Creature | "
                                                                  "staticAbilities$ St")),
                              {{"St", QString::fromUtf8(staticLine)}});
}
} // namespace

TEST(ContinuousAddabilitySpecTest, SelfSetPtStaticFoldsIntoPowerAndToughness)
{
    const AnimateSpec s = animate("Mode$ Continuous | Affected$ Card.Self | SetPower$ 3 | SetToughness$ 2");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.hasPower);
    EXPECT_EQ(s.power, 3);
    EXPECT_TRUE(s.hasToughness);
    EXPECT_EQ(s.toughness, 2);
}

TEST(ContinuousAddabilitySpecTest, PtAndKeywordsMerge)
{
    const AnimateSpec s = animate("Mode$ Continuous | AffectedDefined$ Self | SetPower$ 1 | SetToughness$ 1 | "
                                  "AddKeyword$ Flying");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.keywords, QStringList{"Flying"});
    EXPECT_EQ(s.power, 1);
}

TEST(ContinuousAddabilitySpecTest, LiveOrOtherPtStaticsStayManual)
{
    for (const char *line : {"Mode$ Continuous | Affected$ Card.Self | SetPower$ 3 | CharacteristicDefining$ True",
                             "Mode$ Continuous | Affected$ Card.Self | SetPower$ 3 | AddToughness$ 1",
                             "Mode$ Continuous | Affected$ Creature.YouCtrl | SetPower$ 3",
                             "Mode$ Continuous | Affected$ Card.Self | SetPower$ 3 | Condition$ PlayerTurn"}) {
        EXPECT_TRUE(animate(line).unsupported.contains("grants:staticAbilities")) << line;
    }
}

TEST(ContinuousAddabilitySpecTest, StaticCannotSetWhatTheAnimationAlreadySets)
{
    const AnimateSpec s = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | Power$ 2 | Toughness$ 2 | "
                                            "staticAbilities$ St")),
        {{"St", QStringLiteral("Mode$ Continuous | Affected$ Card.Self | SetPower$ 3")}});
    EXPECT_FALSE(s.isSupported());
}

TEST(ContinuousAddabilitySpecTest, PlainAddPowerAndToughnessBesideASetFoldIntoTheBuff)
{
    const AnimateSpec s = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | Types$ Creature | Power$ 2 | Toughness$ 2 | "
                                            "staticAbilities$ St")),
        {{"St", QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ 3 | AddToughness$ 1")}});
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_EQ(s.addPower, 3);
    EXPECT_EQ(s.addToughness, 1);
    EXPECT_EQ(s.power, 2);
}

TEST(ContinuousAddabilitySpecTest, AdditiveWithNoBaseOrALiveAmountStaysManual)
{
    const AnimateSpec noBase = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | Types$ Creature | staticAbilities$ St")),
        {{"St", QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ 3 | AddToughness$ 1")}});
    EXPECT_TRUE(noBase.unsupported.contains("grants:staticAbilities"));
    const AnimateSpec live = AnimateSpec::parse(
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | Types$ Creature | Power$ 2 | Toughness$ 2 | "
                                            "staticAbilities$ St")),
        {{"St", QStringLiteral("Mode$ Continuous | Affected$ Card.Self | AddPower$ X | AddToughness$ 1")}});
    EXPECT_TRUE(live.unsupported.contains("grants:staticAbilities"));
}
