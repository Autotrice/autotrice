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
    EXPECT_FALSE(CountExpr::parseAmount("TriggeredAttacker$CardCounters.ALL", {}).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount("Equipped$CardCounters.ALL", {}).isSupported());
}
