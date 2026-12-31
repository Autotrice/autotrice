// t8-604: PumpAll Defined$ TargetedOrController (the targeted player, or the targeted card's controller).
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

TEST(T8604WhoChoosesTest, PumpAllNamesTargetedPlayerOrItsController)
{
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ 4 | SubAbility$ DBPump",
                          "SVar:DBPump:DB$ PumpAll | Defined$ TargetedOrController | ValidCards$ Creature | "
                          "KW$ HIDDEN CARDNAME can't block."));
}

TEST(T8604WhoChoosesTest, PumpAllWithoutAnyTargetStaysManual)
{
    EXPECT_FALSE(supported("PumpAll | Defined$ TargetedOrController | ValidCards$ Creature | "
                           "KW$ HIDDEN CARDNAME can't block."));
}
