// W24-12: Dice rolls, coin flips, and cumulative upkeep: support and refusal parity checks.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

FaceSupport supportOf(const char *body)
{
    const QString text = QStringLiteral("Name:Test Card\nManaCost:2\nTypes:Sorcery\n") + QString::fromLatin1(body);
    return checkSupport(CardScript::parse(text).faces[0]);
}

QStringList abilityReasons(const char *body, int index = 0)
{
    const FaceSupport s = supportOf(body);
    return index < s.abilities.size() ? s.abilities[index].reasons : QStringList{QStringLiteral("missing")};
}

bool isSupported(const char *body)
{
    const FaceSupport s = supportOf(body);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

} // namespace

TEST(DiceCoinsUpkeepSpecTest, SupportedRollDiceAndFlipCoinForms)
{
    EXPECT_TRUE(isSupported("A:SP$ RollDice | Sides$ 20 | ResultSubAbilities$ 1-9:DBLose,10-20:DBGain\n"
                            "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"
                            "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"));
    EXPECT_TRUE(isSupported("A:SP$ RollDice | Amount$ 2 | Sides$ 6 | ResultSVar$ Sum | SubAbility$ DBLife\n"
                            "SVar:DBLife:DB$ GainLife | LifeAmount$ Sum\n"));
    EXPECT_TRUE(isSupported("A:SP$ RollDice | Sides$ 6 | ResultSVar$ R | SubAbility$ DBUnless\n"
                            "SVar:DBUnless:DB$ GainLife | LifeAmount$ 5 | UnlessCost$ R | UnlessSwitched$ True\n"));
    EXPECT_TRUE(
        isSupported("A:SP$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBGain,4-6:DBLose | SubAbility$ DBScry\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 2\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"
                    "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"));
    EXPECT_TRUE(isSupported("A:SP$ FlipCoin | WinSubAbility$ DBWin | LoseSubAbility$ DBLose\n"
                            "SVar:DBWin:DB$ GainLife | LifeAmount$ 4\n"
                            "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"));
    EXPECT_TRUE(isSupported("A:SP$ FlipCoin | NoCall$ True | HeadsSubAbility$ DBH | TailsSubAbility$ DBT\n"
                            "SVar:DBH:DB$ Draw | NumCards$ 1\n"
                            "SVar:DBT:DB$ GainLife | LifeAmount$ 2\n"));
}

TEST(DiceCoinsUpkeepSpecTest, UnsupportedDiceAndCoinParametersStayManual)
{
    EXPECT_TRUE(abilityReasons("A:SP$ RollDice | Sides$ 6 | ToVisitYourAttractions$ True\n")
                    .contains(QStringLiteral("param:RollDice.ToVisitYourAttractions")));
    EXPECT_TRUE(abilityReasons("A:SP$ RollDice | Amount$ X | Sides$ 6\nSVar:X:Count$YouCtrl\n")
                    .contains(QStringLiteral("param:RollDice.Amount")));
    EXPECT_TRUE(abilityReasons("A:SP$ RollDice | Sides$ 20 | Modifier$ 2\n")
                    .contains(QStringLiteral("param:RollDice.Modifier")));
    EXPECT_TRUE(
        abilityReasons("A:SP$ RollDice | Sides$ 6 | EvenOddResults$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:RollDice.EvenOddResults")));
    EXPECT_TRUE(abilityReasons("A:SP$ RollDice | Sides$ 6 | ChosenSVar$ A | OtherSVar$ B\n")
                    .contains(QStringLiteral("param:RollDice.ChosenSVar")));
    EXPECT_TRUE(abilityReasons("A:SP$ RollDice | Sides$ 6 | ChosenSVar$ A | OtherSVar$ B\n")
                    .contains(QStringLiteral("param:RollDice.OtherSVar")));

    EXPECT_TRUE(
        abilityReasons(
            "A:SP$ FlipCoin | ValidTgts$ Creature | WinSubAbility$ DBW\nSVar:DBW:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:FlipCoin.ValidTgts")));
    EXPECT_TRUE(
        abilityReasons(
            "A:SP$ FlipCoin | FlipUntilYouLose$ True | WinSubAbility$ DBW\nSVar:DBW:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:FlipCoin.FlipUntilYouLose")));
    EXPECT_TRUE(
        abilityReasons("A:SP$ FlipCoin | Amount$ 2 | WinSubAbility$ DBW\nSVar:DBW:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:FlipCoin.Amount")));
    EXPECT_TRUE(
        abilityReasons(
            "A:SP$ FlipCoin | TargetType$ Creature | WinSubAbility$ DBW\nSVar:DBW:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:FlipCoin.TargetType")));
    EXPECT_TRUE(
        abilityReasons(
            "A:SP$ FlipCoin | TgtPrompt$ Pick a target | WinSubAbility$ DBW\nSVar:DBW:DB$ GainLife | LifeAmount$ 1\n")
            .contains(QStringLiteral("param:FlipCoin.TgtPrompt")));
}

TEST(DiceCoinsUpkeepSpecTest, PromptOrderingAfterDiceOrCoinBranches)
{
    EXPECT_TRUE(
        abilityReasons("A:SP$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBTok,4-6:DBGain | SubAbility$ DBSac\n"
                       "SVar:DBTok:DB$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_saproling\n"
                       "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"
                       "SVar:DBSac:DB$ Sacrifice | SacValid$ Creature\n")
            .contains(QStringLiteral("prompt:after-token")));
    EXPECT_TRUE(
        abilityReasons("A:SP$ FlipCoin | WinSubAbility$ DBFetch | LoseSubAbility$ DBGain | SubAbility$ DBDisc\n"
                       "SVar:DBFetch:DB$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic\n"
                       "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"
                       "SVar:DBDisc:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n")
            .contains(QStringLiteral("prompt:after-changezone")));
}

TEST(DiceCoinsUpkeepSpecTest, CumulativeUpkeepAndUnsupportedTriggersAndReplacements)
{
    const FaceSupport manaUpkeep = checkSupport(
        CardScript::parse("Name:Test Wall\nManaCost:1 U\nTypes:Enchantment\nK:Cumulative upkeep:1 U\n").faces[0]);
    ASSERT_EQ(manaUpkeep.keywordLines.size(), 1);
    EXPECT_TRUE(manaUpkeep.keywordLines[0].parsed);
    ASSERT_EQ(manaUpkeep.abilities.size(), 1);
    EXPECT_TRUE(manaUpkeep.abilities[0].supported) << manaUpkeep.abilities[0].reasons.join(",").toStdString();

    const FaceSupport lifeUpkeep = checkSupport(
        CardScript::parse(
            "Name:Test Life Wall\nManaCost:1 B\nTypes:Enchantment\nK:Cumulative upkeep:PayLife<1>:Pay 1 life.\n")
            .faces[0]);
    ASSERT_EQ(lifeUpkeep.abilities.size(), 1);
    EXPECT_EQ(lifeUpkeep.abilities[0].reasons, QStringList{QStringLiteral("unless:per-counter")});

    const FaceSupport payTrig =
        checkSupport(CardScript::parse("Name:Test Upkeep Watcher\nManaCost:2 R\nTypes:Creature\nPT:2/2\n"
                                       "T:Mode$ PayCumulativeUpkeep | ValidCard$ Card.Self | Execute$ TrigDraw\n"
                                       "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
                         .faces[0]);
    ASSERT_EQ(payTrig.abilities.size(), 1);
    EXPECT_FALSE(payTrig.abilities[0].supported);
    EXPECT_TRUE(payTrig.abilities[0].reasons.contains(QStringLiteral("trigger:PayCumulativeUpkeep")));

    const FaceSupport plusRoll = checkSupport(
        CardScript::parse("Name:Test Roll Booster\nManaCost:1 R\nTypes:Enchantment\n"
                          "R:Event$ RollDice | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ PlusRoll\n"
                          "SVar:PlusRoll:DB$ ReplaceSplit | VarName$ Result\n")
            .faces[0]);
    EXPECT_TRUE(plusRoll.vetoed);
    EXPECT_FALSE(plusRoll.vetoReasons.isEmpty());
}
