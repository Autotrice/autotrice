// Animate RemoveKeywords for non-combat keywords: Animate RemoveKeywords for non-combat keywords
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

TEST(AnimateRemoveKeywordsSpecTest, NonCombatKeywordsAreSupported)
{
    for (const char *kw : {"Hexproof", "Shroud", "Indestructible", "Hexproof & Shroud", "Flying & Indestructible"}) {
        const std::string line =
            std::string("Animate | ValidTgts$ Creature | RemoveKeywords$ ") + kw + " | Duration$ Permanent";
        EXPECT_TRUE(supported(line.c_str())) << kw;
        const std::string eot = std::string("Animate | ValidTgts$ Creature | RemoveKeywords$ ") + kw;
        EXPECT_TRUE(supported(eot.c_str())) << kw;
    }
}

TEST(AnimateRemoveKeywordsSpecTest, ParsesIntoRemoveKeywords)
{
    const ScriptAbility ability =
        ScriptAbility::parse(QStringLiteral("AB$ Animate | Defined$ Self | RemoveKeywords$ Hexproof & Indestructible"));
    const AnimateSpec spec = AnimateSpec::parse(ability, {});
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.removeKeywords, (QStringList{"Hexproof", "Indestructible"}));
}

TEST(AnimateRemoveKeywordsSpecTest, AnimateAllSupported)
{
    EXPECT_TRUE(supported("AnimateAll | ValidCards$ Creature.YouCtrl | RemoveKeywords$ Hexproof"));
}

TEST(AnimateRemoveKeywordsSpecTest, UnknownKeywordsStayManual)
{
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Hexproof & Banding"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Protection:Card.Red"));
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | RemoveKeywords$ Hexproof | staticAbilities$ X"));
}
