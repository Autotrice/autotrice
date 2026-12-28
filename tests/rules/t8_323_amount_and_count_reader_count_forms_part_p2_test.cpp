// Count$Foretold.A.B, Count$MaxSpeed.A.B and Count$IsPrime N.A.B.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CountExpr;

TEST(T8323CountFormsP2, ForetoldPicksTheBranch)
{
    const CountExpr expr = CountExpr::parseAmount("Count$Foretold.5.1", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.foretold = true;
    EXPECT_EQ(expr.evaluate(board), 5);
    board.foretold = false;
    EXPECT_EQ(expr.evaluate(board), 1);
}

TEST(T8323CountFormsP2, ForetoldBranchMayNameAnSVar)
{
    const CountExpr expr = CountExpr::parseAmount("Y", {{"Y", "Count$Foretold.X.1"}, {"X", "Count$YourLifeTotal"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.foretold = true;
    board.yourLife = 7;
    EXPECT_EQ(expr.evaluate(board), 7);
}

TEST(T8323CountFormsP2, MaxSpeedIsSpeedFour)
{
    const CountExpr expr = CountExpr::parseAmount("Count$MaxSpeed.2.1", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.yourSpeed = 3;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.yourSpeed = 4;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8323CountFormsP2, IsPrimeTestsTheOperand)
{
    const CountExpr expr = CountExpr::parseAmount("Count$IsPrime 7.3.0", {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(BoardView{}), 3);
    EXPECT_EQ(CountExpr::parseAmount("Count$IsPrime 9.3.0", {}).evaluate(BoardView{}), 0);
    EXPECT_EQ(CountExpr::parseAmount("Count$IsPrime 1.3.0", {}).evaluate(BoardView{}), 0);
    EXPECT_EQ(CountExpr::parseAmount("Count$IsPrime 2.3.0", {}).evaluate(BoardView{}), 3);
}

TEST(T8323CountFormsP2, IsPrimeReadsAnSVarOperand)
{
    const CountExpr expr = CountExpr::parseAmount(
        "X", {{"X", "Count$IsPrime Y.Z.0"}, {"Y", "Count$YourLifeTotal"}, {"Z", "Count$YourSpeed"}});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.yourLife = 5;
    board.yourSpeed = 2;
    EXPECT_EQ(expr.evaluate(board), 2);
    board.yourLife = 6;
    EXPECT_EQ(expr.evaluate(board), 0);
    EXPECT_FALSE(CountExpr::parseAmount("Count$IsPrime 7.3", {}).isSupported());
}

TEST(T8323CountFormsP2, StackAndRollHistoryStayManual)
{
    EXPECT_FALSE(CountExpr::parseAmount("Count$MaxDistinctOnStack", {}).isSupported());
}

TEST(T8323CountFormsP2, MaxSameStoredRollsReadsTheSourcesStoredDice)
{
    const CountExpr expr = CountExpr::parseAmount("Count$MaxSameStoredRolls", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value()) << "no source: unknown, never zero";
    board.sourceStoredRolls = QList<int>{};
    EXPECT_EQ(expr.evaluate(board), 0);
    board.sourceStoredRolls = QList<int>{3, 1, 3, 6, 3};
    EXPECT_EQ(expr.evaluate(board), 3);
}
