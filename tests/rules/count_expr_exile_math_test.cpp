// Count$ValidExile and the integer count-math modifiers DivideEvenlyDown/Up, Mod, Pow and Abs.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <limits>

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

CardFacts exiled(bool mine)
{
    CardFacts card;
    card.types = {"Instant"};
    card.typesKnown = true;
    card.ownerKnown = true;
    card.youOwn = mine;
    return card;
}

} // namespace

TEST(CountExprExileMath, ValidExileCountsOwnCards)
{
    BoardView board;
    board.yourExile = {exiled(true), exiled(true)};
    board.oppExiles = {exiled(false)};
    EXPECT_EQ(amount("Count$ValidExile Card.YouOwn", {}, board), std::nullopt); // exile not listed: stays manual
    board.exileKnown = true;
    EXPECT_EQ(amount("Count$ValidExile Card.YouOwn", {}, board), 2);
    EXPECT_EQ(amount("Count$ValidExile Card.YouOwn/Plus.1", {}, board), 3);
    EXPECT_EQ(amount("Count$ValidExile Instant.YouOwn,Sorcery.YouOwn", {}, board), 2);
}

TEST(CountExprExileMath, ValidExileReadsEverySupportedSelector)
{
    // ExiledWithSource is a selector property the server reads (Q7b); the count answers Unknown when the exile
    // records aren't known rather than refusing to parse.
    EXPECT_TRUE(CountExpr::parseAmount("Count$ValidExile Card.ExiledWithSource$CardPower", {}).isSupported());
    BoardView board;
    board.exileKnown = true;
    board.yourExile = {exiled(true)};
    const CountExpr remembered = CountExpr::parseAmount("Count$ValidExile Card.IsRemembered", {});
    if (remembered.isSupported()) {
        EXPECT_EQ(remembered.evaluate(board), std::nullopt); // a selector the card can't answer: unknown
    }
}

TEST(CountExprExileMath, MathModifiers)
{
    BoardView board;
    board.yourLife = 7;
    const QMap<QString, QString> svars = {{"N", "Number$3"}, {"X", "Number$2"}};
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyDown.2", {}, board), 3);
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyDown.N", svars, board), 2);
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyUp.2", {}, board), 4);
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyDown.0", {}, board), std::nullopt);
    EXPECT_EQ(amount("Count$YourLifeTotal/Mod.2", {}, board), 1);
    EXPECT_EQ(amount("Number$2/Pow.X", svars, board), 4);
    EXPECT_EQ(amount("Number$2/Pow.31", {}, board), std::nullopt);
    board.yourLife = -4;
    EXPECT_EQ(amount("Count$YourLifeTotal/Abs", {}, board), 4);
    EXPECT_FALSE(CountExpr::parseAmount("Count$YourLifeTotal/Abs.2", {}).isSupported());
}

TEST(CountExprExileMath, DivideUpAndAbsEdgeValuesDoNotOverflow)
{
    BoardView board;
    board.yourLife = std::numeric_limits<int>::max();
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyUp.2", {}, board), 1073741824);
    EXPECT_EQ(amount("Count$YourLifeTotal/DivideEvenlyUp.1", {}, board), std::numeric_limits<int>::max());
    board.yourLife = std::numeric_limits<int>::min();
    EXPECT_EQ(amount("Count$YourLifeTotal/Abs", {}, board), std::nullopt); // -INT_MIN stays manual
    board.yourLife = std::numeric_limits<int>::min() + 1;
    EXPECT_EQ(amount("Count$YourLifeTotal/Abs", {}, board), std::numeric_limits<int>::max());
}

TEST(CountExprExileMath, FaceDownExileStaysUnknownForManaValueFilters)
{
    BoardView board;
    board.exileKnown = true;
    CardFacts faceDown = exiled(true);
    faceDown.typesKnown = false;
    faceDown.types.clear();
    faceDown.cmcKnown = false;
    faceDown.manaCostKnown = false;
    faceDown.colorsKnown = false;
    board.yourExile = {faceDown};
    EXPECT_EQ(amount("Count$ValidExile Card.YouOwn+cmcEQ0", {}, board), std::nullopt);
    EXPECT_EQ(amount("Count$ValidExile Card.YouOwn+Red", {}, board), std::nullopt);
}
