// Connive N and draw-before-discard: Connive N and draw-before-discard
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

TEST(ConniveNSpecTest, NumberIsSupported)
{
    EXPECT_TRUE(supported("Connive | ConniveNum$ 2"));
    EXPECT_TRUE(supported("Connive | ConniveNum$ 3 | ValidTgts$ Creature.YouCtrl"));
}

TEST(ConniveNSpecTest, ComputedAmountIsSupported)
{
    EXPECT_TRUE(supported("Connive | ConniveNum$ X", "SVar:X:Count$xPaid\n"));
}

TEST(ConniveNSpecTest, BadAmountStaysManual)
{
    EXPECT_FALSE(supported("Connive | ConniveNum$ 0"));
    EXPECT_FALSE(supported("Connive | ConniveNum$ Y")); // no such SVar
    EXPECT_FALSE(supported("Connive | ConniveNum$ X")); // X undefined
}

TEST(ConniveNSpecTest, PlainConniveStillSupported)
{
    EXPECT_TRUE(supported("Connive"));
    EXPECT_FALSE(supported("Connive | Bogus$ 1"));
}

TEST(ConniveNSpecTest, ContinuationStageParamsAreNotWrittenInScripts)
{
    // The discard half of a connive with a replaced draw is built by the resolver; a script can't ask for it.
    EXPECT_FALSE(supported("Connive | ConniveStage$ Discard"));
    EXPECT_FALSE(supported("Connive | ConniveCtrl$ 0"));
    EXPECT_FALSE(supported("Connive | ConniveStage$ Draw | ConniveLeft$ 1"));
}
