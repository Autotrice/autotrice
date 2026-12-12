#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(bool known, bool attacked)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.attackedKnown = known;
    f.attackedThisTurn = attacked;
    return f;
}
} // namespace

TEST(ValidSelectorAttacked, Supported)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.YouCtrl+attackedThisTurn").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!attackedThisTurn").isSupported());
}

TEST(ValidSelectorAttacked, Matches)
{
    const ValidSelector s = ValidSelector::parse("Creature.attackedThisTurn");
    EXPECT_EQ(s.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(s.matches(creature(true, false)), Match::No);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}

TEST(ValidSelectorAttacked, Negated)
{
    const ValidSelector s = ValidSelector::parse("Creature.!attackedThisTurn");
    EXPECT_EQ(s.matches(creature(true, true)), Match::No);
    EXPECT_EQ(s.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}
