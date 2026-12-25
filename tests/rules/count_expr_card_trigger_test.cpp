// Amounts read from the attacking creature, the attached host and the triggered player.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;

namespace
{

CardFacts creature()
{
    CardFacts card;
    card.powerKnown = true;
    card.power = 4;
    card.toughness = 5;
    card.cmcKnown = true;
    card.cmc = 3;
    return card;
}

} // namespace

TEST(CountExprCardTrigger, AttackerAndHostProperties)
{
    BoardView board;
    const CountExpr attacker = CountExpr::parseAmount("TriggeredAttacker$CardToughness", {});
    ASSERT_TRUE(attacker.isSupported());
    EXPECT_TRUE(attacker.usesTriggeredAttacker());
    EXPECT_EQ(attacker.evaluate(board), std::nullopt);
    board.triggeredAttacker = creature();
    EXPECT_EQ(attacker.evaluate(board), 5);

    const CountExpr enchanted = CountExpr::parseAmount("Enchanted$CardPower", {});
    const CountExpr equipped = CountExpr::parseAmount("Equipped$CardManaCost", {});
    ASSERT_TRUE(enchanted.isSupported() && equipped.isSupported());
    EXPECT_EQ(enchanted.evaluate(board), std::nullopt);
    board.attachedHostCard = creature();
    EXPECT_EQ(enchanted.evaluate(board), 4);
    EXPECT_EQ(equipped.evaluate(board), 3);
}

TEST(CountExprCardTrigger, OtherPropertiesStayManual)
{
    // Every card list reads the same card properties, `CardCounters.ALL` included.
    EXPECT_TRUE(CountExpr::parseAmount("TriggeredAttacker$CardCounters.ALL", {}).isSupported());
    EXPECT_TRUE(CountExpr::parseAmount("Equipped$CardCounters.ALL", {}).isSupported());
}

TEST(CountExprCardTrigger, TypedManaTotalsReadTheProvenanceRecord)
{
    for (const char *text : {"Count$CastTotalManaSpent Snow", "Count$TotalManaSpent Treasure",
                             "Count$CastTotalManaSpent Cave", "Count$CastTotalManaSpent Desert"}) {
        const CountExpr expr = CountExpr::parseAmount(text, {});
        ASSERT_TRUE(expr.isSupported()) << text;
        BoardView board;
        EXPECT_EQ(expr.evaluate(board), std::nullopt) << text; // no record: stays manual
    }
    const CountExpr snow = CountExpr::parseAmount("Count$CastTotalManaSpent Snow", {});
    BoardView board;
    rules::SpentProvenance spent;
    spent.known = true;
    spent.low[3] = spent.high[3] = 2;
    board.spentFrom = spent;
    EXPECT_EQ(snow.evaluate(board), 2);
    // A range that does not settle the count stays unknown.
    board.spentFrom->high[3] = 3;
    EXPECT_EQ(snow.evaluate(board), std::nullopt);
    board.spentFrom->known = false;
    board.spentFrom->high[3] = 2;
    EXPECT_EQ(snow.evaluate(board), std::nullopt);
}

TEST(CountExprCardTrigger, UnknownManaSourceStaysManual)
{
    EXPECT_FALSE(CountExpr::parseAmount("Count$CastTotalManaSpent Wibble", {}).isSupported());
}
