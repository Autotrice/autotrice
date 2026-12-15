// FlipCoin Amount / FlipUntilYouLose and RollDice Modifier shapes.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

DiceSpec spec(const char *link)
{
    return DiceSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}

const char *kBranches = "SVar:W:DB$ GainLife | LifeAmount$ 2\nSVar:L:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n";
} // namespace

TEST(DiceModifiersSpecTest, FlipCoinAmountParses)
{
    const DiceSpec s = spec("DB$ FlipCoin | Amount$ 3 | WinSubAbility$ W | LoseSubAbility$ L");
    EXPECT_TRUE(s.reasons.isEmpty());
    EXPECT_EQ(s.amount, 3);
    EXPECT_FALSE(s.untilLose);
    EXPECT_TRUE(supported("FlipCoin | Amount$ 3 | WinSubAbility$ W | LoseSubAbility$ L", kBranches));
}

TEST(DiceModifiersSpecTest, FlipCoinAmountVariableStaysManual)
{
    EXPECT_FALSE(spec("DB$ FlipCoin | Amount$ X").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ FlipCoin | Amount$ 0").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ FlipCoin | Amount$ 21").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, FlipUntilYouLoseParses)
{
    const DiceSpec s = spec("DB$ FlipCoin | FlipUntilYouLose$ True | WinSubAbility$ W | LoseSubAbility$ L");
    EXPECT_TRUE(s.reasons.isEmpty());
    EXPECT_TRUE(s.untilLose);
    EXPECT_TRUE(supported("FlipCoin | FlipUntilYouLose$ True | WinSubAbility$ W | LoseSubAbility$ L", kBranches));
}

TEST(DiceModifiersSpecTest, FlipUntilYouLoseWithAmountOrOddValueStaysManual)
{
    EXPECT_FALSE(spec("DB$ FlipCoin | FlipUntilYouLose$ True | Amount$ 2").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ FlipCoin | FlipUntilYouLose$ Maybe").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, RollModifierLiteralParses)
{
    EXPECT_EQ(spec("DB$ RollDice | Sides$ 20 | Modifier$ 3").modifier, 3);
    EXPECT_EQ(spec("DB$ RollDice | Sides$ 20 | Modifier$ -2").modifier, -2);
    EXPECT_TRUE(spec("DB$ RollDice | Sides$ 20 | Modifier$ +1").reasons.isEmpty());
    EXPECT_TRUE(supported("RollDice | Sides$ 20 | Modifier$ 2 | ResultSubAbilities$ 1-10:L,11-22:W", kBranches));
}

TEST(DiceModifiersSpecTest, RollModifierVariableStaysManual)
{
    EXPECT_FALSE(spec("DB$ RollDice | Modifier$ Y").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ RollDice | Modifier$ 5000").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, ModifierOnCoinAndOtherFormsStayManual)
{
    EXPECT_FALSE(spec("DB$ FlipCoin | Modifier$ 1").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ FlipCoin | ValidTgts$ Player | WinSubAbility$ W").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ RollDice | ToVisitYourAttractions$ True").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, MultiDiceSumStillPicksBranch)
{
    const DiceSpec s = spec("DB$ RollDice | Amount$ 2 | Modifier$ 1 | ResultSubAbilities$ 3-6:Lo,7-13:Hi");
    EXPECT_EQ(s.branchFor(8), QStringLiteral("Hi"));
    EXPECT_EQ(s.branchFor(4), QStringLiteral("Lo"));
}
