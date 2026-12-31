// Phasing: Imprinted cleanup when a card phases out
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

TEST(PhasingImprintSpecTest, ImprintedDefinedStaysSupported)
{
    // The phasing cleanup is server-side; the script forms that read an imprint are unchanged.
    EXPECT_TRUE(supported("ChangeZone | Defined$ Imprinted | Origin$ Exile | Destination$ Hand"));
}
