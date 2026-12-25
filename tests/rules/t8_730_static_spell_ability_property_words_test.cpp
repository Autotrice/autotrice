// t8-730: spell/ability property words on cost and activation statics. Made-up scripts; lines are `S:` values.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/spell_ability_selector.h>

using namespace rules;

namespace
{
CastRestrictionStatic parse(const char *line)
{
    return CastRestrictionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}
} // namespace

TEST(T8730StaticSpellAbilityPropertyWordsTest, CantBeActivatedCyclingIsRead)
{
    const CastRestrictionStatic s = parse("Mode$ CantBeActivated | ValidSA$ Activated.Cycling");
    EXPECT_TRUE(s.isSupported()) << s.reasons.join(',').toStdString();
    // No ValidCard$: any card's cycling is stopped, so the hand is covered too.
    EXPECT_TRUE(s.affectedZones.contains(QStringLiteral("hand")));
    EXPECT_TRUE(s.affectedZones.contains(QStringLiteral("battlefield")));

    SpellAbilityFacts cycling;
    cycling.isActivatedAbility = true;
    cycling.isCyclingAbility = true;
    EXPECT_EQ(s.saSelector.matches(cycling), Match::Yes);
    SpellAbilityFacts other;
    other.isActivatedAbility = true;
    EXPECT_EQ(s.saSelector.matches(other), Match::No);
}

TEST(T8730StaticSpellAbilityPropertyWordsTest, CyclingStaticLeavesTheCoverageReasons)
{
    CardFace face;
    const QStringList reasons = checkStaticLine(
        face, ScriptAbility::parse(QStringLiteral("Mode$ CantBeActivated | ValidSA$ Activated.Cycling")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T8730StaticSpellAbilityPropertyWordsTest, CyclingFilterOnCastWithFlashStaysManual)
{
    EXPECT_FALSE(parse("Mode$ CastWithFlash | ValidSA$ Activated.Cycling").isSupported());
}
