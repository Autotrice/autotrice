// ManaCost::addGeneric / foldGeneric: the one place generic mana (CR 107.4, 118.7) is merged into a cost.

#include <gtest/gtest.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_payment.h>

using namespace rules;

TEST(FoldGeneric, AddGenericMergesIntoExistingShard)
{
    ManaCost c = ManaCost::parse("2 G");
    c.addGeneric(3);
    EXPECT_EQ(c.shards.size(), 2);
    EXPECT_EQ(c.genericAmount(), 5);
    EXPECT_EQ(c.shards[0].text, QStringLiteral("5"));
}

TEST(FoldGeneric, AddGenericPrependsWhenNoneAndIgnoresNonPositive)
{
    ManaCost c = ManaCost::parse("G");
    c.addGeneric(0);
    c.addGeneric(-2);
    EXPECT_EQ(c.shards.size(), 1);
    c.addGeneric(2);
    ASSERT_EQ(c.shards.size(), 2);
    EXPECT_EQ(c.shards[0].kind, ManaShard::Generic);
    EXPECT_EQ(c.genericAmount(), 2);
}

TEST(FoldGeneric, FoldCollapsesSplitGenericToOneLeadingShard)
{
    ManaCost c = ManaCost::parse("G 1 W 2");
    c.foldGeneric();
    ASSERT_EQ(c.shards.size(), 3);
    EXPECT_EQ(c.shards[0].kind, ManaShard::Generic);
    EXPECT_EQ(c.shards[0].generic, 3);
    EXPECT_EQ(c.shards[0].text, QStringLiteral("3"));
    EXPECT_EQ(c.manaValue(), 5);
}

TEST(FoldGeneric, FoldDropsZeroGenericAndKeepsOthers)
{
    ManaCost c = ManaCost::parse("0 R");
    c.foldGeneric();
    ASSERT_EQ(c.shards.size(), 1);
    EXPECT_EQ(c.shards[0].kind, ManaShard::Colored);
}

TEST(FoldGeneric, CommanderTaxMergesIntoTheGenericShard)
{
    // CR 903.8: the tax is an additional generic cost, so {2}{G} with tax 2 is one {4} shard and {G}.
    const PaymentPlan plan = planPayment(Cost::parse(QStringLiteral("2 G")), ManaPool(), 2);
    EXPECT_EQ(plan.effectiveCost.mana.shards.size(), 2);
    EXPECT_EQ(plan.effectiveCost.mana.count(ManaShard::Generic), 1);
    EXPECT_EQ(plan.effectiveCost.mana.genericAmount(), 4);
}
