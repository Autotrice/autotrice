// W12-EXPR-PUMP-AND-TAP: a Tap's computed TargetMin$/TargetMax$ and `Card.named<Name>` counts.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFacts named(const QString &name, bool known = true)
{
    CardFacts card;
    card.name = name;
    card.nameKnown = known;
    return card;
}
} // namespace

TEST(PumpTapExpr, TapBoundsReadTheSvars)
{
    const QMap<QString, QString> svars = {{"X", "Count$xPaid"}};
    const ScriptAbility tap =
        ScriptAbility::parse("AB$ Tap | Cost$ X X 1 T | TargetMin$ X | TargetMax$ X | ValidTgts$ Land");
    EXPECT_TRUE(checkAbilityLink(tap, false, &svars).isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Untap | TargetMin$ 0 | TargetMax$ X | ValidTgts$ Land"),
                                 false, &svars)
                    .isEmpty());
    // No SVars: the bound can't be read, as before.
    EXPECT_FALSE(checkAbilityLink(tap).isEmpty());
    // A bound the server can't count stays manual.
    const QMap<QString, QString> bad = {{"X", "Count$NoSuchThing"}};
    EXPECT_FALSE(checkAbilityLink(tap, false, &bad).isEmpty());
    // Without a target the bound means nothing.
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ Tap | Defined$ Self | TargetMax$ X"), false, &svars).isEmpty());
}

TEST(PumpTapExpr, NamedCardCount)
{
    const QMap<QString, QString> svars = {{"X", "Count$ValidGraveyard Card.namedMuscle Burst/Plus.1"},
                                          {"Y", "Count$ValidGraveyard Card.namedMuscle Burst+YouOwn"}};
    const CountExpr plus = CountExpr::parseAmount("X", svars);
    ASSERT_TRUE(plus.isSupported());
    BoardView board;
    board.yourGraveyard = {named("Muscle Burst"), named("Giant Growth"), named("Muscle Burst")};
    board.oppGraveyards = {named("Muscle Burst")};
    EXPECT_EQ(plus.evaluate(board), 4); // every graveyard, plus the one resolving
    board.yourGraveyard.append(named("", false));
    EXPECT_FALSE(plus.evaluate(board).has_value()); // a card whose name can't be told makes the count a guess
    EXPECT_TRUE(CountExpr::parseAmount("Y", svars).isSupported());
    const QMap<QString, QString> emptyNamed = {{"Z", "Count$ValidGraveyard Card.named   "},
                                               {"W", "Count$ValidGraveyard Card.named"}};
    EXPECT_FALSE(CountExpr::parseAmount("Z", emptyNamed).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("W", emptyNamed).isSupported());
}

TEST(PumpTapExpr, PumpAllZone)
{
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | PumpZone$ Battlefield"))
            .isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | PumpZone$ Hand"))
            .isEmpty());
    // PumpZone$ Stack is read since #1786; a zone the checker names nowhere (Command) stays manual.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | PumpZone$ Stack"))
            .isEmpty());
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | PumpZone$ Command"))
            .contains("param:PumpAll.PumpZone"));
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse("SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | Duration$ UntilNextEndStep"))
                    .contains("param:PumpAll.Duration"));
}
