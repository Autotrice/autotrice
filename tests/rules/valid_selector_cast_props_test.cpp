#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts spell(const QString &type, bool castKnown, const QString &zone, bool manaKnown, const QString &cost)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {type};
    f.youControl = true;
    f.castFromKnown = castKnown;
    f.castFromZone = zone;
    f.manaCostKnown = manaKnown;
    f.manaCost = cost;
    return f;
}
} // namespace

TEST(ValidSelectorCastProps, Supported)
{
    EXPECT_TRUE(ValidSelector::parse("Card.!wasCastFromYourHand").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.wasCastFromExile+!token").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.hasXCost").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.hasXCost").isSupported());
}

TEST(ValidSelectorCastProps, NotCastFromYourHand)
{
    const ValidSelector s = ValidSelector::parse("Card.!wasCastFromYourHand");
    EXPECT_EQ(s.matches(spell("Creature", true, "grave", false, "")), Match::Yes);
    EXPECT_EQ(s.matches(spell("Creature", true, "hand", false, "")), Match::No);
    // Never seen cast (or a permanent that left the stack): not "not cast from hand".
    EXPECT_EQ(s.matches(spell("Creature", false, "", false, "")), Match::Unknown);

    const ValidSelector typed = ValidSelector::parse("Creature.!wasCastFromYourHand");
    EXPECT_EQ(typed.matches(spell("Creature", true, "rfg", false, "")), Match::Yes);
    EXPECT_EQ(typed.matches(spell("Instant", true, "rfg", false, "")), Match::No);
    EXPECT_EQ(typed.matches(spell("Creature", false, "", false, "")), Match::Unknown);
}

TEST(ValidSelectorCastProps, CastFromExile)
{
    const ValidSelector s = ValidSelector::parse("Card.wasCastFromExile");
    EXPECT_EQ(s.matches(spell("Creature", true, "rfg", false, "")), Match::Yes);
    EXPECT_EQ(s.matches(spell("Creature", true, "hand", false, "")), Match::No);
    EXPECT_EQ(s.matches(spell("Creature", false, "", false, "")), Match::Unknown);

    const ValidSelector typed = ValidSelector::parse("Creature.wasCastFromExile");
    EXPECT_EQ(typed.matches(spell("Creature", true, "rfg", false, "")), Match::Yes);
    EXPECT_EQ(typed.matches(spell("Sorcery", true, "rfg", false, "")), Match::No);
    EXPECT_EQ(typed.matches(spell("Creature", false, "", false, "")), Match::Unknown);
}

TEST(ValidSelectorCastProps, HasXCost)
{
    const ValidSelector s = ValidSelector::parse("Card.hasXCost");
    EXPECT_EQ(s.matches(spell("Creature", false, "", true, "X R G")), Match::Yes);
    EXPECT_EQ(s.matches(spell("Creature", false, "", true, "2 R")), Match::No);
    EXPECT_EQ(s.matches(spell("Land", false, "", true, "")), Match::No);
    EXPECT_EQ(s.matches(spell("Creature", false, "", false, "")), Match::Unknown);

    const ValidSelector typed = ValidSelector::parse("Creature.hasXCost");
    EXPECT_EQ(typed.matches(spell("Creature", false, "", true, "X")), Match::Yes);
    EXPECT_EQ(typed.matches(spell("Sorcery", false, "", true, "X")), Match::No);
    EXPECT_EQ(typed.matches(spell("Creature", false, "", false, "X")), Match::Unknown);
}
