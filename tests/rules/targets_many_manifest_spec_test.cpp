// Manifest with several targets: Manifest with several targets
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(TargetsManyManifestSpecTest, SeveralTargetPlayersSupported)
{
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Opponent | TargetMax$ 3"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2 | Amount$ 2"));
}

TEST(TargetsManyManifestSpecTest, SingleTargetPlayerSupported)
{
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Player"));
    EXPECT_TRUE(supported("Manifest | ValidTgts$ Opponent | TargetMax$ 1"));
}

TEST(TargetsManyManifestSpecTest, OutOfScopeFormsStayManual)
{
    EXPECT_FALSE(supported("ManifestDread | ValidTgts$ Player | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMax$ X", "SVar:X:Count$Valid Creature"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Creature | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMin$ 3 | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | TargetMax$ 2"));
    EXPECT_FALSE(supported("Manifest | ValidTgts$ Player | TargetMax$ 2 | DefinedPlayer$ You"));
    EXPECT_FALSE(supported("Incubate | ValidTgts$ Player | TargetMax$ 2"));
}
