// t6u-valid-a: selector properties that had no parser yet (Plan 6 wave 2, ungrouped).
#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}
} // namespace

// `Artifact+Creature` / `Creature+YouCtrl`: Forge's dotless conjunction is a base word plus properties.
TEST(T6uValidA, PlusJoinsBaseAndProperties)
{
    EXPECT_TRUE(ValidSelector::parse("Artifact+Creature").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature+YouCtrl").isSupported());

    CardFacts artifactCreature = creature();
    artifactCreature.types.append(QStringLiteral("Artifact"));
    EXPECT_EQ(match("Artifact+Creature", artifactCreature), Match::Yes);
    EXPECT_EQ(match("Artifact+Creature", creature()), Match::No);

    CardFacts mine = creature();
    mine.youControl = true;
    EXPECT_EQ(match("Creature+YouCtrl", mine), Match::Yes);
    EXPECT_EQ(match("Creature+YouCtrl", creature()), Match::No);
}

// A bare property is a property of the card: `!ChosenCard` is `Card.!ChosenCard`.
TEST(T6uValidA, BareNegatedProperty)
{
    EXPECT_TRUE(ValidSelector::parse("!ChosenCard").isSupported());
    CardFacts f = creature();
    EXPECT_EQ(match("!ChosenCard", f), Match::Unknown);
    f.chosenCardKnown = true;
    EXPECT_EQ(match("!ChosenCard", f), Match::Yes);
    f.isChosenCard = true;
    EXPECT_EQ(match("!ChosenCard", f), Match::No);
}

// OwnerDoesntControl: the card is controlled by a player other than its owner.
TEST(T6uValidA, OwnerDoesntControl)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.OwnerDoesntControl").isSupported());
    CardFacts f = creature();
    f.ownerKnown = true;
    f.ownerId = 1;
    f.controllerId = 2;
    EXPECT_EQ(match("Creature.OwnerDoesntControl", f), Match::Yes);
    f.controllerId = 1;
    EXPECT_EQ(match("Creature.OwnerDoesntControl", f), Match::No);
    f.ownerKnown = false;
    EXPECT_EQ(match("Creature.OwnerDoesntControl", f), Match::Unknown);
    f.ownerKnown = true;
    f.controllerId = -1;
    EXPECT_EQ(match("Creature.OwnerDoesntControl", f), Match::Unknown);
}

// `CastSa Spell.<prop>`: the prefix names the cast record, whose properties read like Card's.
TEST(T6uValidA, CastSaSpellPrefix)
{
    EXPECT_TRUE(ValidSelector::parse("CastSa Spell.ManaSpent EQ0").isSupported());
    CardFacts f = creature();
    EXPECT_EQ(match("CastSa Spell.ManaSpent EQ0", f), Match::Unknown);
    f.manaSpent = {0, 0};
    EXPECT_EQ(match("CastSa Spell.ManaSpent EQ0", f), Match::Yes);
    f.manaSpent = {1, 0};
    EXPECT_EQ(match("CastSa Spell.ManaSpent EQ0", f), Match::No);
}

// Harnessed and FullyUnlocked read designations the server keeps on the card.
TEST(T6uValidA, HarnessedAndFullyUnlocked)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.harnessed").isSupported());
    EXPECT_TRUE(ValidSelector::parse("FullyUnlocked").isSupported());
    EXPECT_TRUE(ValidSelector::parse("!FullyUnlocked").isSupported());
    CardFacts f = creature();
    EXPECT_EQ(match("Creature.harnessed", f), Match::Unknown);
    EXPECT_EQ(match("FullyUnlocked", f), Match::Unknown);
    f.harnessedKnown = true;
    f.fullyUnlockedKnown = true;
    EXPECT_EQ(match("Creature.harnessed", f), Match::No);
    EXPECT_EQ(match("FullyUnlocked", f), Match::No);
    EXPECT_EQ(match("!FullyUnlocked", f), Match::Yes);
    f.harnessed = true;
    f.fullyUnlocked = true;
    EXPECT_EQ(match("Creature.harnessed", f), Match::Yes);
    EXPECT_EQ(match("FullyUnlocked", f), Match::Yes);
    EXPECT_EQ(match("!FullyUnlocked", f), Match::No);
}
