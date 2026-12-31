// EndTurn: exile the stack and end the turn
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

TEST(EndturnSpecTest, BareEndTurnIsSupported)
{
    EXPECT_TRUE(supported("EndTurn | Cost$ 1 U U"));
}

TEST(EndturnSpecTest, EndTurnAsSubAbilityIsSupported)
{
    EXPECT_TRUE(supported("Draw | NumCards$ 7 | SubAbility$ DBEnd", "SVar:DBEnd:DB$ EndTurn"));
}

TEST(EndturnSpecTest, EndTurnWithAnyParameterStaysManual)
{
    EXPECT_FALSE(supported("EndTurn | Defined$ You"));
    EXPECT_FALSE(supported("EndTurn | ValidTgts$ Player"));
}
