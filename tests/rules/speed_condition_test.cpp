// SPEED: Condition$ MaxSpeed and Count$YourSpeed read the player's speed (CR 702.179). Lines are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

TEST(PlayerSpeed, MaxSpeedConditionNeedsSpeedFour)
{
    const StaticCondition c = StaticCondition::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | Condition$ MaxSpeed")));
    ASSERT_TRUE(c.isSupported());
    BoardView board;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
    for (int speed = 0; speed <= 4; ++speed) {
        board.yourSpeed = speed;
        EXPECT_EQ(c.evaluate(c.measure(board, {})), speed == 4 ? Match::Yes : Match::No) << speed;
    }
}

TEST(PlayerSpeed, YourSpeedCount)
{
    const CountExpr expr = CountExpr::parse(QStringLiteral("Count$YourSpeed"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.yourSpeed = 3;
    EXPECT_EQ(expr.evaluate(board), 3);
}
