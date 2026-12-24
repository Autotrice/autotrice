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

CardFacts landFacts(const QStringList &types, bool youControl = true)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.types = types;
    facts.youControl = youControl;
    return facts;
}

TEST(T8296AmountReader, UrzaLandsNeedsTheThreeSubtypesNotTheNames)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), 1); // an empty board answers "no"
    board.battlefield.append(landFacts({"Land", "Urza's", "Mine"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Tower"}));
    EXPECT_EQ(expr.evaluate(board), 1);
    // CR 205.3i: a permanent with the subtype counts whatever it is called.
    board.battlefield.append(landFacts({"Land", "Urza's", "Power-Plant"}));
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8296AmountReader, UrzaLandsIgnoresOpponentsAndNonLands)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    BoardView board;
    board.battlefield.append(landFacts({"Land", "Urza's", "Mine"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Tower"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Power-Plant"}, false));
    board.battlefield.append(landFacts({"Artifact", "Urza's", "Power-Plant"}));
    EXPECT_EQ(expr.evaluate(board), 1);
}

TEST(T8296AmountReader, UrzaLandsFaceDownPermanentIsTypelessNotUnknown)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    BoardView board;
    board.battlefield.append(landFacts({"Land", "Urza's", "Mine"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Tower"}));
    CardFacts down = landFacts({});
    down.typesKnown = false; // how the server fills a face-down permanent
    down.faceDownKnown = true;
    down.faceDown = true;
    board.battlefield.append(down);
    EXPECT_EQ(expr.evaluate(board), 1);
}

TEST(T8296AmountReader, UrzaLandsUnknownOrMutableTypesAreNotGuessed)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    BoardView board;
    board.battlefield.append(landFacts({"Land", "Urza's", "Mine"}));
    CardFacts unknown = landFacts({});
    unknown.typesKnown = false;
    board.battlefield.append(unknown);
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.battlefield.last() = landFacts({"Land", "Urza's", "Tower"});
    board.battlefield.last().typesMutable = true;
    EXPECT_FALSE(expr.evaluate(board).has_value());
}

TEST(T8296AmountReader, UrzaLandsCompleteKnownSetHoldsDespiteUnknownPermanent)
{
    const CountExpr expr = amountOf("Count$UrzaLands.2.1");
    BoardView board;
    board.battlefield.append(landFacts({"Land", "Urza's", "Mine"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Tower"}));
    board.battlefield.append(landFacts({"Land", "Urza's", "Power-Plant"}));
    CardFacts unknown = landFacts({});
    unknown.typesKnown = false;
    board.battlefield.append(unknown);
    EXPECT_EQ(expr.evaluate(board), 2);
}

} // namespace
