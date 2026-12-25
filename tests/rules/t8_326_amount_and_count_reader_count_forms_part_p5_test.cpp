// Count$xColorPaid <C>, plus the already-supported Count$UnlockedDoors and TriggeredPlayersTargets$Amount forms.
#include <gtest/gtest.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CountExpr;

TEST(T8326CountFormsP5, XColorPaidReadsTheSettledSplit)
{
    const CountExpr expr = CountExpr::parseAmount("Count$xColorPaid B", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no settled split: stays manual
    board.xColorPaid = QList<int>{0, 0, 3, 1, 0, 0};
    EXPECT_EQ(expr.evaluate(board), 3);
    EXPECT_EQ(CountExpr::parseAmount("Count$xColorPaid R", {}).evaluate(board), 1);
}

TEST(T8326CountFormsP5, XColorPaidReadsThroughAnSVar)
{
    const CountExpr expr = CountExpr::parseAmount("BManaPaid", {{"BManaPaid", "Count$xColorPaid B"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.xColorPaid = QList<int>{0, 0, 2, 0, 0, 0};
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8326CountFormsP5, XColorPaidNeedsOneColourLetter)
{
    EXPECT_FALSE(CountExpr::parseAmount("Count$xColorPaid", {}).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("Count$xColorPaid Q", {}).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("Count$xColorPaid BR", {}).isSupported());
}

TEST(T8326CountFormsP5, AlreadySupportedFormsStayParsed)
{
    EXPECT_TRUE(CountExpr::parseAmount("TriggeredPlayersTargets$Amount", {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount("Count$UnlockedDoors", {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount("X", {{"X", "Count$UnlockedDoors"}}).isSupported());
    BoardView board;
    board.triggerTargetPlayersCount = 2;
    EXPECT_EQ(CountExpr::parseAmount("TriggeredPlayersTargets$Amount", {}).evaluate(board), 2);
}

TEST(T8326CountFormsP5, XColorSplitSettlesOnlyWhenSpendMatchesPrintedCost)
{
    const rules::ManaCost cost = rules::ManaCost::parse("X B");
    // X=2: B for the shard, then 2 R. WUBRGC order.
    EXPECT_EQ(cost.xColorSplit({0, 0, 1, 2, 0, 0}, 2), (QList<int>{0, 0, 0, 2, 0, 0}));
    // A {1} tax: 2B 2R spent for X=2 is not the printed cost, so nothing is settled.
    EXPECT_TRUE(cost.xColorSplit({0, 0, 2, 2, 0, 0}, 2).isEmpty());
    // Fewer colored than the printed shard needs (colour conversion).
    EXPECT_TRUE(cost.xColorSplit({0, 0, 0, 3, 0, 0}, 2).isEmpty());
}
