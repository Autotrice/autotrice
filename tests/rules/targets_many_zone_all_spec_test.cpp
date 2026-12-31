// ChangeZoneAll with several targets: ValidTgts$ with TargetMin$ / TargetMax$ above 1 acts on each target player's
// zone. Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(TargetsManyZoneAllSpecTest, TwoTargetPlayersGraveyardsAreSupported)
{
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | ChangeType$ Card | "
                          "Origin$ Graveyard | Destination$ Exile"));
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | ChangeType$ Card | "
                          "Origin$ Graveyard | Destination$ Exile"));
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Opponent | TargetMax$ 3 | ChangeType$ Card | "
                          "Origin$ Hand | Destination$ Library | Shuffle$ True"));
}

TEST(TargetsManyZoneAllSpecTest, SingleTargetStillSupported)
{
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Player | ChangeType$ Card | Origin$ Graveyard | "
                          "Destination$ Exile"));
}

// #2395 judges ChangeZoneAll's bounds by the shared target planner: a count the server works out from the board is
// read, while a bound that reads the target it bounds (or an unreadable count) stays manual.
TEST(TargetsManyZoneAllSpecTest, ComputedBoundStaysManual)
{
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ X | TargetMax$ X | ChangeType$ Card | "
                          "Origin$ Graveyard | Destination$ Exile",
                          "SVar:X:Count$Valid Creature\n"));
    EXPECT_FALSE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ X | TargetMax$ X | ChangeType$ Card | "
                           "Origin$ Graveyard | Destination$ Exile",
                           "SVar:X:Targeted$CardPower\n"));
    EXPECT_FALSE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ X | TargetMax$ X | ChangeType$ Card | "
                           "Origin$ Graveyard | Destination$ Exile",
                           "SVar:X:Count$Bogus\n"));
}

TEST(TargetsManyZoneAllSpecTest, CardTargetsStayManual)
{
    EXPECT_FALSE(supported("ChangeZoneAll | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | ChangeType$ Card | "
                           "Origin$ Graveyard | Destination$ Exile"));
}

TEST(TargetsManyZoneAllSpecTest, ImpossibleBoundsStayManual)
{
    EXPECT_FALSE(supported("ChangeZoneAll | ValidTgts$ Player | TargetMin$ 3 | TargetMax$ 2 | ChangeType$ Card | "
                           "Origin$ Graveyard | Destination$ Exile"));
}
