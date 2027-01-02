// t8-637: `Event$ Counter | ValidSA$ Spell,Activated,Triggered | Layer$ CantHappen` (Spider-Punk): abilities, not only
// spells, can't be countered. Scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec specOf(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(line) + QLatin1Char('\n');
    const CardFace face = CardScript::parse(text).faces[0];
    return face.replacements.isEmpty() ? ReplacementSpec{} : ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(T8637CounterShield, SpellsAndBothAbilityKindsAreReadFromValidSA)
{
    const ReplacementSpec spec = specOf("R:Event$ Counter | ValidSA$ Spell,Activated,Triggered | Layer$ CantHappen | "
                                        "ActiveZones$ Battlefield | Description$ x");
    EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_FALSE(spec.counterGrant().spells.isEmpty());
    EXPECT_TRUE(spec.counterGrant().activated);
    EXPECT_TRUE(spec.counterGrant().triggered);
}

TEST(T8637CounterShield, OnlyTheNamedAbilityKindIsShielded)
{
    const ReplacementSpec spec =
        specOf("R:Event$ Counter | ValidSA$ Triggered | Layer$ CantHappen | ActiveZones$ Battlefield");
    EXPECT_EQ(spec.kind, ReplacementSpec::GrantedCantBeCountered);
    EXPECT_FALSE(spec.counterGrant().activated);
    EXPECT_TRUE(spec.counterGrant().triggered);
    EXPECT_TRUE(spec.counterGrant().spells.isEmpty());
}

TEST(T8637CounterShield, AbilityWordsWithASpellSelectorOrUnknownWordStayManual)
{
    EXPECT_FALSE(specOf("R:Event$ Counter | ValidSA$ Spell,Activated | ValidCard$ Creature | Layer$ CantHappen | "
                        "ActiveZones$ Battlefield")
                     .isApplied());
    EXPECT_FALSE(
        specOf("R:Event$ Counter | ValidSA$ Spell,Stifled | Layer$ CantHappen | ActiveZones$ Battlefield").isApplied());
}
