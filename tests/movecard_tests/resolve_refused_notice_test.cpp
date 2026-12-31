/** @file resolve_refused_notice_test.cpp
 *  @brief B1: gaplog::resolveRefusedNotice builds the RESOLVE_REFUSED notice every resolver site sends; fields
 *         without a value stay unset.
 *  @ingroup Tests
 */

#include "game/server_gap_recorder.h"

#include <gtest/gtest.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

TEST(ResolveRefusedNotice, FullNoticeCarriesEveryField)
{
    const Event_GameLogNotice n =
        gaplog::resolveRefusedNotice(7, QStringLiteral("Bear"), QStringLiteral("table"), QStringLiteral("why"));
    EXPECT_EQ(n.notice_type(), Event_GameLogNotice::RESOLVE_REFUSED);
    EXPECT_EQ(n.card_id(), 7);
    EXPECT_EQ(n.card_name(), "Bear");
    EXPECT_EQ(n.zone_name(), "table");
    EXPECT_EQ(n.reason(), "why");
}

TEST(ResolveRefusedNotice, UnnamedHiddenCardLeavesNameUnset)
{
    const Event_GameLogNotice n = gaplog::resolveRefusedNotice(3, {}, QStringLiteral("table"), QStringLiteral("r"));
    EXPECT_TRUE(n.has_card_id());
    EXPECT_FALSE(n.has_card_name());
    EXPECT_TRUE(n.has_zone_name());
}

TEST(ResolveRefusedNotice, TriggerWithNoObjectLeavesIdAndZoneUnset)
{
    const Event_GameLogNotice n = gaplog::resolveRefusedNotice(-1, QStringLiteral("Saga"), {}, QStringLiteral("r"));
    EXPECT_FALSE(n.has_card_id());
    EXPECT_FALSE(n.has_zone_name());
    EXPECT_EQ(n.card_name(), "Saga");
    EXPECT_EQ(n.reason(), "r");
}

TEST(ResolveRefusedNotice, AlwaysNamedKeepsAnEmptyNameSet)
{
    const Event_GameLogNotice n =
        gaplog::resolveRefusedNotice(3, {}, QStringLiteral("table"), QStringLiteral("r"), true);
    EXPECT_TRUE(n.has_card_name());
    EXPECT_EQ(n.card_name(), "");
}

} // namespace
