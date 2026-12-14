// W22-8: `IsImprinted` / `!IsImprinted` selector properties: the card is among the cards imprinted on the source.
// Facts are hand-built; the server fills them in imprint_effect_test.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(bool imprintedKnown, bool imprinted)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    c.imprintedKnown = imprintedKnown;
    c.isImprinted = imprinted;
    return c;
}
} // namespace

TEST(ImprintEffectSpecTest, IsImprintedIsASupportedProperty)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.IsImprinted").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!IsImprinted").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.IsImprintedBogus").isSupported());
}

TEST(ImprintEffectSpecTest, IsImprintedMatchesOnlyImprintedCards)
{
    const ValidSelector in = ValidSelector::parse("Creature.IsImprinted");
    EXPECT_EQ(in.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(in.matches(creature(true, false)), Match::No);
    const ValidSelector out = ValidSelector::parse("Creature.!IsImprinted");
    EXPECT_EQ(out.matches(creature(true, true)), Match::No);
    EXPECT_EQ(out.matches(creature(true, false)), Match::Yes);
}

TEST(ImprintEffectSpecTest, UnknownWithoutASourceStaysUnanswerable)
{
    EXPECT_EQ(ValidSelector::parse("Creature.IsImprinted").matches(creature(false, false)), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Creature.!IsImprinted").matches(creature(false, false)), Match::Unknown);
}
