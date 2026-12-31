/** @file g6_latelink_record_test.cpp
 *  @brief review-G6-L3: the late link records (late_link.h) move with the planned chain's indexes: a splice drops
 *         the marker's record and shifts the later ones, an insert opens a gap, and the records of a chain spliced in
 *         land at its offset.
 *  @ingroup Tests
 */

#include "game/effects/late_link.h"

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using resolvesegment::LateLink;
using Why = resolvesegment::LateLink::Why;

TEST(LateLinkRecordTest, ARecordIsFoundAtItsLinkOnly)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 2, Why::VoteAfterQuestion);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 2, Why::VoteAfterQuestion));
    EXPECT_FALSE(resolvesegment::lateLinkIs(records, 2, Why::RepeatPass));
    EXPECT_EQ(resolvesegment::lateLinkAt(records, 1), nullptr);
    EXPECT_FALSE(resolvesegment::isLateUnless(resolvesegment::lateLinkAt(records, 2)));
}

TEST(LateLinkRecordTest, BothUnlessReasonsAreLateUnless)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 0, Why::UnlessReadsPick);
    resolvesegment::setLateLink(records, 1, Why::UnlessPerPass);
    EXPECT_TRUE(resolvesegment::isLateUnless(resolvesegment::lateLinkAt(records, 0)));
    EXPECT_TRUE(resolvesegment::isLateUnless(resolvesegment::lateLinkAt(records, 1)));
}

TEST(LateLinkRecordTest, ALinkHoldsOneRecord)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 3, Why::UnlessReadsPick);
    resolvesegment::setLateLink(records, 3, Why::RepeatPass);
    ASSERT_EQ(records.size(), 1);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 3, Why::RepeatPass));
}

TEST(LateLinkRecordTest, ASpliceDropsTheMarkerAndShiftsTheLaterLinks)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 1, Why::UnlessReadsPick);
    resolvesegment::setLateLink(records, 4, Why::VoteAfterQuestion);
    resolvesegment::setLateLink(records, 7, Why::RepeatPass);
    resolvesegment::spliceLateLinks(records, 4, 2); // link 4 became three links
    ASSERT_EQ(records.size(), 2);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 1, Why::UnlessReadsPick));
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 9, Why::RepeatPass));
}

TEST(LateLinkRecordTest, ADroppedMarkerPullsTheLaterLinksBack)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 5, Why::UnlessPerPass);
    resolvesegment::spliceLateLinks(records, 2, -1); // link 2 became nothing
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 4, Why::UnlessPerPass));
}

TEST(LateLinkRecordTest, AnInsertMovesTheLinksFromThereOn)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 2, Why::VoteAfterQuestion);
    resolvesegment::setLateLink(records, 3, Why::RepeatPass);
    resolvesegment::insertLateLinkGap(records, 3);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 2, Why::VoteAfterQuestion));
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 4, Why::RepeatPass));
    EXPECT_EQ(resolvesegment::lateLinkAt(records, 3), nullptr);
}

TEST(LateLinkRecordTest, ASplicedChainsRecordsLandAtItsOffset)
{
    QList<LateLink> records;
    QList<LateLink> inner;
    resolvesegment::setLateLink(inner, 0, Why::UnlessPerPass);
    resolvesegment::setLateLink(inner, 2, Why::RepeatPass);
    resolvesegment::addLateLinks(records, inner, 5);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 5, Why::UnlessPerPass));
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 7, Why::RepeatPass));
}

TEST(LateLinkRecordTest, DroppingALinksRecordLeavesTheOthers)
{
    QList<LateLink> records;
    resolvesegment::setLateLink(records, 0, Why::UnlessReadsPick);
    resolvesegment::setLateLink(records, 1, Why::VoteAfterQuestion);
    resolvesegment::dropLateLinkAt(records, 0);
    EXPECT_EQ(resolvesegment::lateLinkAt(records, 0), nullptr);
    EXPECT_TRUE(resolvesegment::lateLinkIs(records, 1, Why::VoteAfterQuestion));
}

} // namespace
