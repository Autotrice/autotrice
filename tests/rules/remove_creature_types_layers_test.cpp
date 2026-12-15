/** @file remove_creature_types_layers_test.cpp
 *  @brief `RemoveCreatureTypes$` statics that share a line with RemoveAllAbilities$, SetColor$, base P/T or a
 *         `Creature` selector (CR 205.1a, 613.1d, 613.6).
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{
rules::FaceSupport supportOf(const QString &line)
{
    const QString text = "Name:X\nManaCost:2 U\nTypes:Enchantment Aura\n" + line + "\n";
    return rules::checkSupport(rules::CardScript::parse(text).faces[0]);
}
} // namespace

TEST(RemoveCreatureTypesLayers, LosesAbilitiesAndBecomesAnotherCreature)
{
    EXPECT_FALSE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetPower$ 1 | "
                           "SetToughness$ 1 | SetColor$ Blue | RemoveAllAbilities$ True | AddType$ Creature & Newt | "
                           "RemoveCardTypes$ True | RemoveCreatureTypes$ True")
                     .vetoed);
    EXPECT_FALSE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 0 | SetToughness$ 4 | "
                           "AddType$ Treefolk | RemoveCreatureTypes$ True | RemoveAllAbilities$ True")
                     .vetoed);
    EXPECT_FALSE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetPower$ 0 | "
                           "SetToughness$ 1 | AddType$ Turtle | RemoveCreatureTypes$ True | RemoveAllAbilities$ True | "
                           "Secondary$ True")
                     .vetoed);
}

TEST(RemoveCreatureTypesLayers, CreatureSelectorIsStableWhileTheTypeStays)
{
    EXPECT_FALSE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ -4 | "
                           "AddType$ Salamander | RemoveCreatureTypes$ True")
                     .vetoed);
    // Losing the card type without adding it back would change who the later layers match.
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | SetPower$ 1 | "
                          "SetToughness$ 1 | AddType$ Newt | RemoveCardTypes$ True | RemoveCreatureTypes$ True")
                    .vetoed);
}

TEST(RemoveCreatureTypesLayers, WhatStaysManual)
{
    // A keyword grant would be removed again by the same line's RemoveAllAbilities$ (same timestamp).
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | SetPower$ 1 | SetToughness$ 1 | "
                          "AddType$ Citizen | RemoveCreatureTypes$ True | RemoveAllAbilities$ True | "
                          "AddKeyword$ Defender")
                    .vetoed);
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddType$ Citizen | "
                          "RemoveCreatureTypes$ True | SetName$ Merchant")
                    .vetoed);
}
