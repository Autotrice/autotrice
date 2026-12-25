// Count$xColorPaid <C>, plus the already-supported Count$UnlockedDoors and TriggeredPlayersTargets$Amount forms.
#include <gtest/gtest.h>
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
