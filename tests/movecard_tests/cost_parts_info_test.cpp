/** @file cost_parts_info_test.cpp
 *  @brief costinfo::fillCostParts: a Forge `Cost$` goes on the wire as typed parts.
 *  @ingroup Tests
 */

#include "game/server_cost_info.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/serverinfo_cost_part.pb.h>

namespace
{

using Parts = google::protobuf::RepeatedPtrField<ServerInfo_CostPart>;

Parts partsOf(const char *cost)
{
    Parts parts;
    costinfo::fillCostParts(QString::fromLatin1(cost), &parts, QStringLiteral("Beacon"));
    return parts;
}

TEST(CostPartsInfoTest, ScriptOnlyMarkersAreNotParts)
{
    for (const char *cost : {"Mandatory Sac<1/Creature>", "XMin1 Sac<1/Creature>", "XCantBe0 Sac<1/Creature>"}) {
        const Parts parts = partsOf(cost);
        ASSERT_EQ(parts.size(), 1) << cost;
        EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::SACRIFICE) << cost;
    }
}

TEST(CostPartsInfoTest, TapIsOnePart)
{
    const Parts parts = partsOf("T");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::TAP);
    EXPECT_EQ(parts.Get(0).text(), "{T}");
}

TEST(CostPartsInfoTest, ManaIsOnePartWithItsShards)
{
    const Parts parts = partsOf("2 G");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::MANA);
    ASSERT_EQ(parts.Get(0).mana_shards_size(), 2);
    EXPECT_EQ(parts.Get(0).mana_shards(0), "2");
    EXPECT_EQ(parts.Get(0).mana_shards(1), "G");
    EXPECT_FALSE(parts.Get(0).amount_is_x());
    EXPECT_EQ(parts.Get(0).text(), "{2}{G}");
}

TEST(CostPartsInfoTest, SacrificeNamesItsSelector)
{
    const Parts parts = partsOf("Sac<1/Creature.Other>");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::SACRIFICE);
    EXPECT_EQ(parts.Get(0).amount(), 1);
    EXPECT_EQ(parts.Get(0).selector(), "Creature.Other");
    EXPECT_EQ(parts.Get(0).raw(), "Sac<1/Creature.Other>");
    EXPECT_EQ(parts.Get(0).text(), "Sacrifice another creature");
    EXPECT_EQ(parts.Get(0).selector_text(), "another creature");
}

TEST(CostPartsInfoTest, SelectorTextSkipsNonCardSelectorsAndSpecialDiscardForms)
{
    const Parts nonCard = partsOf("PayLife<2> SubCounter<1/P1P1>");
    ASSERT_EQ(nonCard.size(), 2);
    EXPECT_FALSE(nonCard.Get(0).has_selector_text());
    EXPECT_FALSE(nonCard.Get(1).has_selector_text());

    const Parts discardSpecial =
        partsOf("Discard<1/Random> Discard<1/Hand> Discard<1/Card> ExileFromGrave<1/Creature>");
    ASSERT_EQ(discardSpecial.size(), 4);
    EXPECT_FALSE(discardSpecial.Get(0).has_selector_text());
    EXPECT_FALSE(discardSpecial.Get(1).has_selector_text());
    EXPECT_EQ(discardSpecial.Get(2).selector_text(), "card");
    EXPECT_EQ(discardSpecial.Get(3).selector_text(), "creature card");
}

TEST(CostPartsInfoTest, PartsKeepTheirOrderAndAmounts)
{
    const Parts parts = partsOf("PayLife<2> Discard<1/Card>");
    ASSERT_EQ(parts.size(), 2);
    EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::PAY_LIFE);
    EXPECT_EQ(parts.Get(0).amount(), 2);
    EXPECT_EQ(parts.Get(0).text(), "Pay 2 life");
    EXPECT_EQ(parts.Get(1).kind(), ServerInfo_CostPart::DISCARD);
    EXPECT_EQ(parts.Get(1).amount(), 1);
    EXPECT_EQ(parts.Get(1).text(), "Discard a card");
}

TEST(CostPartsInfoTest, XManaIsFlagged)
{
    const Parts parts = partsOf("X R");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_TRUE(parts.Get(0).amount_is_x());
    ASSERT_EQ(parts.Get(0).mana_shards_size(), 2);
    EXPECT_EQ(parts.Get(0).mana_shards(0), "X");
}

TEST(CostPartsInfoTest, XAmountIsFlagged)
{
    const Parts parts = partsOf("SubCounter<X/LOYALTY>");
    ASSERT_EQ(parts.size(), 1);
    EXPECT_EQ(parts.Get(0).kind(), ServerInfo_CostPart::SUB_COUNTER);
    EXPECT_TRUE(parts.Get(0).amount_is_x());
    EXPECT_EQ(parts.Get(0).amount(), 0);
    EXPECT_FALSE(parts.Get(0).has_selector_text());
    EXPECT_EQ(parts.Get(0).text().find('<'), std::string::npos) << parts.Get(0).text();
}

} // namespace
