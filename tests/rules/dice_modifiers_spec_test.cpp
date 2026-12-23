// FlipCoin Amount / FlipUntilYouLose and RollDice Modifier shapes.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/replacement_spec.h>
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
    EXPECT_FALSE(spec("DB$ FlipCoin | ValidTgts$ Bogus.Selector | WinSubAbility$ W").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ RollDice | ToVisitYourAttractions$ True").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, MultiDiceSumStillPicksBranch)
{
    const DiceSpec s = spec("DB$ RollDice | Amount$ 2 | Modifier$ 1 | ResultSubAbilities$ 3-6:Lo,7-13:Hi");
    EXPECT_EQ(s.branchFor(8), QStringLiteral("Hi"));
    EXPECT_EQ(s.branchFor(4), QStringLiteral("Lo"));
}

namespace
{
DiceSpec specWith(const char *link, const QMap<QString, QString> &svars)
{
    return DiceSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)), &svars);
}

const QMap<QString, QString> kCounts = {{"X", "Count$ValidHand Card.YouOwn"}, {"Y", "Count$ValidHand Card.YouOwn"}};
} // namespace

TEST(DiceModifiersSpecTest, ComputedAmountAndModifierParseWithSvars)
{
    const DiceSpec s = specWith("DB$ RollDice | Amount$ X | Sides$ 6 | Modifier$ Y", kCounts);
    EXPECT_TRUE(s.reasons.isEmpty());
    EXPECT_EQ(s.amountText, QStringLiteral("X"));
    EXPECT_EQ(s.modifierText, QStringLiteral("Y"));
    // Without the face's SVars the count can't be read, and an unreadable count stays manual.
    EXPECT_FALSE(spec("DB$ RollDice | Amount$ X").reasons.isEmpty());
    EXPECT_FALSE(specWith("DB$ RollDice | Amount$ Nope", kCounts).reasons.isEmpty());
    // #2734: a coin flip counts its flips the same way.
    const DiceSpec coins = specWith("DB$ FlipCoin | Amount$ X", kCounts);
    EXPECT_TRUE(coins.reasons.isEmpty()) << coins.reasons.join(",").toStdString();
    EXPECT_EQ(coins.amountText, QStringLiteral("X"));
    EXPECT_FALSE(spec("DB$ FlipCoin | Amount$ X").reasons.isEmpty());
    EXPECT_FALSE(specWith("DB$ FlipCoin | Amount$ Nope", kCounts).reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, ComputedAmountIsSupportedOnASpell)
{
    EXPECT_TRUE(supported("RollDice | Amount$ X | Sides$ 6 | ResultSubAbilities$ 1-6:L,Else:W",
                          "SVar:X:Count$ValidHand Card.YouOwn\nSVar:W:DB$ GainLife | LifeAmount$ 2\n"
                          "SVar:L:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"));
}

TEST(DiceModifiersSpecTest, ChosenAndOtherResultParse)
{
    const DiceSpec s = spec("SP$ RollDice | Amount$ 2 | Sides$ 8 | ChosenSVar$ X | OtherSVar$ Y | SubAbility$ DBDraw");
    EXPECT_TRUE(s.reasons.isEmpty());
    EXPECT_EQ(s.chosenSVar, QStringLiteral("X"));
    EXPECT_EQ(s.otherSVar, QStringLiteral("Y"));
    EXPECT_TRUE(supported("RollDice | Amount$ 2 | Sides$ 8 | ChosenSVar$ X | OtherSVar$ Y | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBLife\n"
                          "SVar:DBLife:DB$ GainLife | LifeAmount$ Y\n"));
}

TEST(DiceModifiersSpecTest, ChosenResultNeedsTwoDiceAndAName)
{
    EXPECT_FALSE(spec("DB$ RollDice | Sides$ 8 | ChosenSVar$ X").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ RollDice | Amount$ 2 | OtherSVar$ Y").reasons.isEmpty());
    EXPECT_FALSE(spec("DB$ RollDice | Amount$ 2 | ChosenSVar$ X | OtherSVar$ X").reasons.isEmpty());
    EXPECT_FALSE(specWith("DB$ RollDice | Amount$ X | ChosenSVar$ A", kCounts).reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, EvenOddResultsDeclareTheirCounts)
{
    const DiceSpec s = specWith("DB$ RollDice | Amount$ X | Sides$ 6 | EvenOddResults$ True", kCounts);
    EXPECT_TRUE(s.reasons.isEmpty());
    EXPECT_TRUE(s.evenOdd);
    EXPECT_TRUE(supported(
        "RollDice | Amount$ X | Sides$ 6 | EvenOddResults$ True | SubAbility$ DBTok",
        "SVar:X:Count$ValidHand Card.YouOwn\nSVar:DBTok:DB$ GainLife | LifeAmount$ OddResults | SubAbility$ DBLose\n"
        "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ EvenResults\n"));
    EXPECT_FALSE(spec("DB$ RollDice | EvenOddResults$ Maybe").reasons.isEmpty());
}

TEST(DiceModifiersSpecTest, PlusRollReplacementIsApplied)
{
    const QString text = QStringLiteral(
        "Name:Test Advantage\nManaCost:1\nTypes:Enchantment\n"
        "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ PlusRoll | Description$ d\n"
        "SVar:PlusRoll:DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Plus.1 | SubAbility$ Ign\n"
        "SVar:Ign:DB$ ReplaceEffect | VarName$ Ignore | VarValue$ ReplaceCount$Ignore/Plus.1\n");
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.replacements.size(), 1);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(spec.kind, ReplacementSpec::RollDiceAdvantageLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_FALSE(checkSupport(face).vetoedByReplacement);
}

TEST(DiceModifiersSpecTest, OtherPlusRollShapesStayManual)
{
    const QString text =
        QStringLiteral("Name:Test Rig\nManaCost:1\nTypes:Enchantment\n"
                       "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ Opponent | ReplaceWith$ PlusRoll\n"
                       "SVar:PlusRoll:DB$ ReplaceEffect | VarName$ Number | VarValue$ ReplaceCount$Number/Plus.1\n");
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    EXPECT_NE(ReplacementSpec::parse(face, face.replacements[0]).kind, ReplacementSpec::RollDiceAdvantageLine);
}
