// W23-3: ManaConvert server enforcement, Mana.ValidTgts, and remaining mana-x: W23-3: ManaConvert server enforcement,
// Mana.ValidTgts, and remaining mana-x Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(ManaConvertValidtgtsSpecTest, PlayerTargetIsSupported)
{
    EXPECT_TRUE(supported("Mana | ValidTgts$ Player | Produced$ R | Amount$ 2"));
    EXPECT_TRUE(supported("Mana | ValidTgts$ Opponent | Produced$ Any"));
    EXPECT_TRUE(supported("Mana | ValidTgts$ Player | Produced$ C | TargetMin$ 1 | TargetMax$ 1"));
}

TEST(ManaConvertValidtgtsSpecTest, CardTargetStaysManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Creature | Produced$ R"));
    EXPECT_FALSE(supported("Mana | ValidTgts$ Any | Produced$ R"));
}

TEST(ManaConvertValidtgtsSpecTest, TargetWithDefinedStaysManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Player | Defined$ Opponent | Produced$ R"));
}

TEST(ManaConvertValidtgtsSpecTest, SeveralTargetsStayManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Player | Produced$ R | TargetMax$ 2"));
}
