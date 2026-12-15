// RollDice `Amount$ N`: several dice roll together and their sum picks the branch.

#include <gtest/gtest.h>
#include <libcockatrice/rules/dice_spec.h>

using namespace rules;

TEST(DiceAmount, LiteralCountParses)
{
    const DiceSpec spec = DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Amount$ 3 | Sides$ 6"));
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.amount, 3);
}

TEST(DiceAmount, DefaultIsOneDie)
{
    EXPECT_EQ(DiceSpec::parse(ScriptAbility::parse("DB$ RollDice")).amount, 1);
}

TEST(DiceAmount, VariableOrHugeCountIsManual)
{
    EXPECT_FALSE(DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Amount$ X")).reasons.isEmpty());
    EXPECT_FALSE(DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Amount$ 0")).reasons.isEmpty());
    EXPECT_FALSE(DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Amount$ 99")).reasons.isEmpty());
}

TEST(DiceAmount, CoinFlipCountParses)
{
    const DiceSpec spec = DiceSpec::parse(ScriptAbility::parse("DB$ FlipCoin | Amount$ 2"));
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.amount, 2);
}

TEST(DiceAmount, SumPicksBranch)
{
    const DiceSpec spec =
        DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Amount$ 2 | ResultSubAbilities$ 2-6:Lo,7-12:Hi"));
    EXPECT_EQ(spec.branchFor(5), QStringLiteral("Lo"));
    EXPECT_EQ(spec.branchFor(9), QStringLiteral("Hi"));
}
