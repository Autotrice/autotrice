// W20-8 + W23-10: banding combat damage stays manual. (Soulbond pairing is automated by E5: soulbond_spec_test.)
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

TEST(SoulbondBandingSpecTest, PairedSelectorReadsTheRecordedPair)
{
    // E3: the selectors parse; the server answers Unknown (manual) unless it recorded the pair.
    EXPECT_TRUE(supported("Destroy | ValidTgts$ Creature.Paired"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.PairedWith"));
}

TEST(SoulbondBandingSpecTest, GrantingBandingStaysManual)
{
    // Pump KW$ Banding is supported since L7 (#1553).
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | KW$ Banding"));
}

TEST(SoulbondBandingSpecTest, PlainAbilityStillSupported)
{
    EXPECT_TRUE(supported("Draw | NumCards$ 1"));
}
