// W11-EXPR-DEAL-DAMAGE: amounts DealDamage and its kin read (two-way counts with SVar results, Adamant, the greatest
// value in a graveyard).
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

std::optional<int> amount(const QString &text, const QMap<QString, QString> &svars, const BoardView &board)
{
    const CountExpr expr = CountExpr::parseAmount(text, svars);
    EXPECT_TRUE(expr.isSupported()) << text.toStdString() << ": " << expr.unsupported.join(';').toStdString();
    return expr.evaluate(board);
}

} // namespace

TEST(CountExprDamage, CompareResultsMayNameSvars)
{
    const QMap<QString, QString> svars = {{"X", "Count$xPaid"}, {"Z", "SVar$X/Twice"}};
    BoardView board;
    board.xPaid = 5;
    EXPECT_EQ(amount("Count$Compare X LT6.X.Z", svars, board), 5);
    board.xPaid = 6;
    EXPECT_EQ(amount("Count$Compare X LT6.X.Z", svars, board), 12);
}

TEST(CountExprDamage, KickedAndGiftResultsMayNameSvars)
{
    const QMap<QString, QString> svars = {{"Y", "Number$4"}, {"Z", "Count$YourLifeTotal"}};
    BoardView board;
    board.yourLife = 7;
    EXPECT_EQ(amount("Count$Kicked.Y.Z", svars, board), std::nullopt);
    board.timesKicked = 1;
    board.giftPromised = false;
    EXPECT_EQ(amount("Count$Kicked.Y.Z", svars, board), 4);
    EXPECT_EQ(amount("Count$PromisedGift.Y.Z", svars, board), 7);
    EXPECT_FALSE(CountExpr::parseAmount("Count$Kicked.Y.Q", svars).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("Count$Kicked.4", svars).isSupported());
}

TEST(CountExprDamage, ValuesInsideAResultAreStillReported)
{
    const QMap<QString, QString> svars = {{"Y", "Targeted$CardPower"}};
    EXPECT_TRUE(CountExpr::parseAmount("Count$Kicked.Y.2", svars).usesTarget());
}

TEST(CountExprDamage, Adamant)
{
    BoardView board;
    EXPECT_EQ(amount("Count$Adamant.Red.4.3", {}, board), std::nullopt);
    board.manaSpent = QList<int>{0, 0, 0, 2, 3, 0};
    EXPECT_EQ(amount("Count$Adamant.Red.4.3", {}, board), 3);
    EXPECT_EQ(amount("Count$Adamant.Green.4.3", {}, board), 4);
    // #2529: Any is three or more mana of some one colour.
    EXPECT_TRUE(CountExpr::parseAmount("Count$Adamant.Any.4.3", {}).isSupported());
    EXPECT_EQ(amount("Count$Adamant.Any.4.3", {}, board), 4);
    board.manaSpent = QList<int>{1, 1, 1, 2, 0, 0};
    EXPECT_EQ(amount("Count$Adamant.Any.4.3", {}, board), 3);
    // Colourless is not a colour: three colourless mana is not adamant.
    board.manaSpent = QList<int>{0, 0, 0, 0, 0, 3};
    EXPECT_EQ(amount("Count$Adamant.Any.4.3", {}, board), 3);
    board.manaSpent = QList<int>{0, 0, 0, 0, 3, 3};
    EXPECT_EQ(amount("Count$Adamant.Any.4.3", {}, board), 4);
    EXPECT_FALSE(CountExpr::parseAmount("Count$Adamant.Plaid.4.3", {}).isSupported());
}

TEST(CountExprDamage, GreatestPowerInGraveyard)
{
    CardFacts small;
    small.types = {"Creature"};
    small.typesKnown = true;
    small.power = 2;
    small.powerKnown = true;
    CardFacts big = small;
    big.power = 6;
    BoardView board;
    board.yourGraveyard = {small, big};
    EXPECT_EQ(amount("Count$ValidGraveyard Creature$GreatestCardPower", {}, board), 6);
}
