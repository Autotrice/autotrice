#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts aura()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Enchantment", "Aura"};
    f.attachedKnown = true;
    f.monstrousKnown = true;
    return f;
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

TEST(ValidSelectorHost, AttachedToCardTypes)
{
    CardFacts onCreature = aura();
    onCreature.attached = true;
    onCreature.attachedToTypesKnown = true;
    onCreature.mutableCold().attachedToTypes = {"Creature", "Elf"};
    EXPECT_EQ(test("Aura.AttachedTo Creature", onCreature), Match::Yes);
    EXPECT_EQ(test("Aura.AttachedTo Land", onCreature), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Permanent", onCreature), Match::Yes);
    EXPECT_EQ(test("Creature,Permanent.AttachedTo Creature", onCreature), Match::Yes);

    CardFacts onLand = aura();
    onLand.attached = true;
    onLand.attachedToTypesKnown = true;
    onLand.mutableCold().attachedToTypes = {"Land", "Forest"};
    EXPECT_EQ(test("Aura.AttachedTo Creature", onLand), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Land", onLand), Match::Yes);

    // Attached to nothing (or to a player) is a firm No, whatever the host fields say.
    const CardFacts loose = aura();
    EXPECT_EQ(test("Aura.AttachedTo Creature", loose), Match::No);
    EXPECT_EQ(test("Aura.AttachedTo Permanent", loose), Match::No);
}

TEST(ValidSelectorHost, UnreadableHostAndForeignFactsAreUnknown)
{
    CardFacts unreadable = aura();
    unreadable.attached = true; // host types not read
    EXPECT_EQ(test("Aura.AttachedTo Creature", unreadable), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Permanent", unreadable), Match::Yes);
    // A host with a token's guessed types: Creature is answered, Land is not.
    unreadable.mutableCold().attachedToTypes = {"Creature"};
    EXPECT_EQ(test("Aura.AttachedTo Creature", unreadable), Match::Unknown);
    const CardFacts blank;
    EXPECT_EQ(test("Aura.AttachedTo Creature", blank), Match::Unknown);
    EXPECT_EQ(test("Aura.AttachedTo Land", blank), Match::Unknown);
    CardFacts typesMutable = aura();
    typesMutable.attached = true;
    typesMutable.attachedToTypesKnown = true;
    typesMutable.mutableCold().attachedToTypes = {"Creature"};
    typesMutable.typesMutable = true;
    EXPECT_EQ(test("Aura.AttachedTo Creature", typesMutable), Match::Unknown);
}

TEST(ValidSelectorHost, IsMonstrous)
{
    CardFacts c;
    c.typesKnown = true;
    c.types = {"Creature"};
    EXPECT_EQ(test("Card.IsMonstrous", c), Match::Unknown);
    c.monstrousKnown = true;
    EXPECT_EQ(test("Card.IsMonstrous", c), Match::No);
    c.monstrous = true;
    EXPECT_EQ(test("Card.IsMonstrous", c), Match::Yes);
}

TEST(ValidSelectorHost, NestedHostSelectorsAreSupported)
{
    for (const char *text : {"Aura.AttachedTo Creature.YouCtrl", "Aura.AttachedTo Permanent.YouCtrl",
                             "Aura.AttachedTo Creature.EquippedBy", "Aura.AttachedTo Creature.EnchantedBy",
                             "Aura.AttachedTo Targeted", "Aura.AttachedTo Player", "Aura.AttachedTo You",
                             "Aura.AttachedTo Creature.IsRemembered", "Aura.AttachedTo  Creature"}) {
        EXPECT_TRUE(ValidSelector::parse(text).isSupported()) << text;
    }
}

TEST(ValidSelectorHost, FurtherHostPropertiesStayRefused)
{
    for (const char *text : {"Aura.AttachedTo", "Aura.IsMonstrousNow", "Aura.AttachedTo Creature.bogusProp"}) {
        EXPECT_FALSE(ValidSelector::parse(text).isSupported()) << text;
    }
}
