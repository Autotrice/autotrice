// P3d2: ActivationFirstCombat tells a second combat from the first (38 cards)
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(ActivationFirstCombatSpecTest, FirstCombatWithListedPhasesIsAutomated)
{
    EXPECT_TRUE(supported("GainLife | LifeAmount$ 2 | ActivationPhases$ Upkeep->Declare Blockers | "
                          "ActivationFirstCombat$ True"));
}

TEST(ActivationFirstCombatSpecTest, FirstCombatWithoutPhasesStaysManual)
{
    EXPECT_FALSE(supported("GainLife | LifeAmount$ 2 | ActivationFirstCombat$ True"));
}

TEST(ActivationFirstCombatSpecTest, CombatCountStartsAtZero)
{
    EXPECT_EQ(TurnHistory().combatsBegun, 0);
}
