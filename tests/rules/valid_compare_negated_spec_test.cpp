// E2: stat comparisons and negated properties: E2: stat comparisons and negated properties
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ValidCompareNegatedSpecTest, NegatedXNeedsXAllowed)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEX").isSupported());
    const ValidSelector s = ValidSelector::parse("Creature.!cmcLEX", true);
    EXPECT_TRUE(s.isSupported());
    EXPECT_TRUE(s.usesX());
    EXPECT_EQ(s.xVar, QStringLiteral("X"));
    EXPECT_FALSE(ValidSelector::parse("Creature.!powerLTY", true).isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!powerLTY", true, true).isSupported());
}

TEST(ValidCompareNegatedSpecTest, NegatedXMatches)
{
    const ValidSelector s = ValidSelector::parse("Creature.!cmcLEX", true);
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.cmcKnown = true;
    c.cmc = 3;
    EXPECT_EQ(s.matches(c), Match::Unknown); // X not bound
    c.xValue = 2;
    EXPECT_EQ(s.matches(c), Match::Yes);
    c.xValue = 3;
    EXPECT_EQ(s.matches(c), Match::No);
    c.cmcKnown = false;
    EXPECT_EQ(s.matches(c), Match::Unknown);
}

TEST(ValidCompareNegatedSpecTest, UnknownPropertyStaysUnsupportedWhenNegated)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.!bogusProp", true).isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEZ", true).isSupported());
}

TEST(ValidCompareNegatedSpecTest, DestroyAllWithNegatedX)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.!cmcLEX", "SVar:X:Number$2"));
    EXPECT_FALSE(supported("DestroyAll | ValidCards$ Creature.!bogusProp", "SVar:X:Number$2"));
}
