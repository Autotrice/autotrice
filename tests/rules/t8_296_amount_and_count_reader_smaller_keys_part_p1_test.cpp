// Count$Initiative.A.B and Count$UrzaLands.A.B through the shared CountExpr reader.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using namespace rules;

namespace
{

CountExpr amountOf(const char *head)
{
    const QMap<QString, QString> svars{{QStringLiteral("X"), QString::fromLatin1(head)}};
    return CountExpr::parseAmount(QStringLiteral("X"), svars);
}

TEST(T8296AmountReader, InitiativeHeadPicksBranch)
{
    const CountExpr expr = amountOf("Count$Initiative.2.1");
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.youHaveInitiative = false;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.youHaveInitiative = true;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8296AmountReader, UrzaLandsHeadPicksBranch)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.youControlUrzaSet = false;
    EXPECT_EQ(expr.evaluate(board), 1);
    board.youControlUrzaSet = true;
    EXPECT_EQ(expr.evaluate(board), 2);
}

} // namespace
