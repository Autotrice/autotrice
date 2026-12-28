// D2: Continuous AddAbility and grants:staticAbilities: D2: Continuous AddAbility and grants:staticAbilities
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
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

namespace
{
AbilityGrant grantOf(const char *granted, const char *extraSvar = nullptr)
{
    CardFace face;
    face.svars.insert("G", QString::fromUtf8(granted));
    if (extraSvar) {
        face.svars.insert("X", QString::fromUtf8(extraSvar));
    }
    return AbilityGrant::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ G")), face);
}
} // namespace

TEST(ContinuousAddabilitySpecTest, GrantedAbilityWithATurnGateRuns)
{
    for (const char *line : {"AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | PlayerTurn$ True",
                             "AB$ Draw | Cost$ 2 | NumCards$ 1 | OpponentTurn$ True",
                             "AB$ Pump | Cost$ T | Defined$ Self | NumAtt$ 1 | PlayerTurn$ True"}) {
        const AbilityGrant g = grantOf(line);
        EXPECT_TRUE(g.runs) << line;
        EXPECT_TRUE(g.activatedOnly) << line;
        EXPECT_TRUE(g.unsupported.isEmpty()) << line;
    }
}

TEST(ContinuousAddabilitySpecTest, GrantedAbilityWithAPerTurnLimitRuns)
{
    for (const char *line : {"AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | ActivationLimit$ 1",
                             "AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | PlayerTurn$ True | "
                             "ActivationLimit$ 2"}) {
        const AbilityGrant g = grantOf(line);
        EXPECT_TRUE(g.runs) << line;
        EXPECT_TRUE(g.activatedOnly) << line;
    }
}

TEST(ContinuousAddabilitySpecTest, GrantedAbilityWithABadLimitOrAnUnreadGateStaysManual)
{
    for (const char *line : {"AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | ActivationLimit$ X",
                             "AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1 | ActivationLimit$ 0",
                             "AB$ Draw | Cost$ T | NumCards$ 1 | Boast$ True | PlayerTurn$ True",
                             "AB$ Draw | Cost$ T | NumCards$ 1 | ActivationZone$ Graveyard | PlayerTurn$ True"}) {
        EXPECT_FALSE(grantOf(line).runs) << line;
    }
}

// R2c1: a loyalty ability handed to a planeswalker (Planeswalker$ True, cost one loyalty part) runs on the activate
// path.
TEST(ContinuousAddabilitySpecTest, GrantedLoyaltyAbilitiesRunForEachApi)
{
    for (const char *line :
         {"AB$ Token | Cost$ SubCounter<4/LOYALTY> | Planeswalker$ True | TokenScript$ w_1_1_soldier",
          "AB$ Token | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | TokenScript$ w_1_1_soldier",
          "AB$ DealDamage | Cost$ SubCounter<4/LOYALTY> | Planeswalker$ True | ValidTgts$ Any | "
          "NumDmg$ 3",
          "AB$ Pump | Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | ValidTgts$ Creature | "
          "NumAtt$ 2",
          "AB$ PutCounter | Cost$ SubCounter<10/LOYALTY> | Planeswalker$ True | Defined$ Self | "
          "CounterType$ P1P1 | CounterNum$ 1"}) {
        const AbilityGrant g = grantOf(line);
        EXPECT_TRUE(g.runs) << line;
        EXPECT_TRUE(g.activatedOnly) << line;
        EXPECT_TRUE(g.unsupported.isEmpty()) << line << " " << g.unsupported.join(",").toStdString();
    }
}

TEST(ContinuousAddabilitySpecTest, GrantedLoyaltyAbilityWithExtraCostOrWrongMarkerStaysManual)
{
    for (const char *line :
         {"AB$ Token | Cost$ 1 SubCounter<2/LOYALTY> | Planeswalker$ True | TokenScript$ w_1_1_soldier",
          "AB$ Token | Cost$ T SubCounter<2/LOYALTY> | Planeswalker$ True | TokenScript$ w_1_1_soldier",
          "AB$ Token | Cost$ SubCounter<2/LOYALTY> Sac<1/Creature> | Planeswalker$ True | "
          "TokenScript$ w_1_1_soldier",
          "AB$ Token | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ False | TokenScript$ w_1_1_soldier",
          "AB$ Token | Cost$ T | Planeswalker$ True | TokenScript$ w_1_1_soldier"}) {
        EXPECT_FALSE(grantOf(line).runs) << line;
    }
}

// The loyalty cost makes a loyalty ability (CR 606.1): the same rules apply without `Planeswalker$`.
TEST(ContinuousAddabilitySpecTest, GrantedLoyaltyCostLineWithoutPlaneswalkerIsALoyaltyAbility)
{
    const CardFace f = CardScript::parse(QStringLiteral("Name:Host\nManaCost:2\nTypes:Artifact\n")).faces.value(0);
    const ScriptAbility plain =
        ScriptAbility::parse(QStringLiteral("AB$ Token | Cost$ SubCounter<2/LOYALTY> | TokenScript$ w_1_1_soldier"));
    EXPECT_FALSE(grantedActivationRuns(f, plain));
    EXPECT_TRUE(grantedActivationRuns(f, plain, true));
    const ScriptAbility extra =
        ScriptAbility::parse(QStringLiteral("AB$ Token | Cost$ T SubCounter<2/LOYALTY> | TokenScript$ w_1_1_soldier"));
    EXPECT_FALSE(grantedActivationRuns(f, extra, true)) << "a loyalty ability pays its loyalty part and nothing else";
}

TEST(ContinuousAddabilitySpecTest, LoyaltyLinesAreReadOnlyOnTheContinuousGrantPath)
{
    // A line gained from another card's abilities (the default) never reads a loyalty cost.
    const CardFace f = CardScript::parse(QStringLiteral("Name:Host\nManaCost:2\nTypes:Artifact\n")).faces.value(0);
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("AB$ Token | Cost$ SubCounter<2/LOYALTY> | Planeswalker$ True | TokenScript$ w_1_1_soldier"));
    EXPECT_FALSE(grantedActivationRuns(f, line));
    EXPECT_TRUE(grantedActivationRuns(f, line, true));
}
