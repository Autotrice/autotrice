// Animate RemoveAllAbilities$ True: Animate RemoveAllAbilities$ True
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(AnimateRemoveAllSpecTest, AnimateAndAnimateAllAreSupported)
{
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Power$ 1 | Toughness$ 1"));
    EXPECT_TRUE(supported("Animate | Defined$ Self | RemoveAllAbilities$ True | Duration$ Permanent"));
    EXPECT_TRUE(supported("AnimateAll | ValidCards$ Creature.YouCtrl | RemoveAllAbilities$ True"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | RemoveCreatureTypes$ True"));
}

TEST(AnimateRemoveAllSpecTest, ParsesIntoRemoveAllAbilities)
{
    const ScriptAbility ability =
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | RemoveAllAbilities$ True"));
    const AnimateSpec spec = AnimateSpec::parse(ability, {});
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.removeAllAbilities);
}

TEST(AnimateRemoveAllSpecTest, OtherFormsStayManual)
{
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | RemoveAllAbilities$ False"));
    // One effect: the removal applies first, then the keyword grant (the buff is read as the same line).
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Keywords$ Flying"));
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | RemoveAllAbilities$ True | Duration$ Perpetual"));
    // Town-Razer Tyrant: only some abilities go, which the animation doesn't read (#3020).
    EXPECT_FALSE(supported("Animate | ValidTgts$ Land.nonBasic+YouDontCtrl | RemoveNonManaAbilities$ True | "
                           "Duration$ Permanent"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Land.nonBasic+YouDontCtrl | RemoveAllAbilities$ True | "
                          "Duration$ Permanent"));
}
