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
    // blockedThisTurn reads a turn-history record, so it no longer needs the combat flag.
    EXPECT_TRUE(ValidSelector::parse("Creature.blockedThisTurn").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!blockedThisTurn").isSupported());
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

// Q1c: source-relative combat and zone qualifiers.
TEST(ValidSelectorCombatZone, CombatRefsNeedTheCaller)
{
    for (const char *form : {"Creature.blockingRemembered", "Creature.blockedRemembered",
                             "Creature.blockedByRemembered", "Creature.blockedBySourceLKI"}) {
        EXPECT_FALSE(ValidSelector::parse(form).isSupported()) << form;
        EXPECT_TRUE(ValidSelector::parse(form, {.allowCombatRefs = true}).isSupported()) << form;
    }
}

TEST(ValidSelectorCombatZone, RememberedCombatMatches)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    EXPECT_EQ(ValidSelector::parse("Creature.blockingRemembered", {.allowCombatRefs = true}).matches(f),
              Match::Unknown);
    f.blockingRememberedKnown = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockingRemembered", {.allowCombatRefs = true}).matches(f), Match::No);
    f.blockingRemembered = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockingRemembered", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.blockedByRememberedKnown = true;
    f.blockedByRemembered = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedByRemembered", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.blockedRememberedKnown = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedRemembered", {.allowCombatRefs = true}).matches(f), Match::No);
    f.blockedThisTurnKnown = true;
    f.blockedThisTurn = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedThisTurn", {.allowCombatRefs = true}).matches(f), Match::Yes);
    f.blockedBySourceKnown = true;
    EXPECT_EQ(ValidSelector::parse("Creature.blockedBySourceLKI", {.allowCombatRefs = true}).matches(f), Match::No);
}

TEST(ValidSelectorCombatZone, ZoneQualifiers)
{
    for (const char *form : {"Card.inZoneHand", "Card.inZoneGraveyard", "Card.inZoneExile"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
    }
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    EXPECT_EQ(ValidSelector::parse("Card.inZoneHand").matches(f), Match::Unknown);
    f.zoneName = "hand";
    EXPECT_EQ(ValidSelector::parse("Card.inZoneHand").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.inZoneGraveyard").matches(f), Match::No);
    f.zoneName = "grave";
    EXPECT_EQ(ValidSelector::parse("Card.inZoneGraveyard").matches(f), Match::Yes);
    f.zoneName = "rfg";
    EXPECT_EQ(ValidSelector::parse("Card.inZoneExile").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Card.inZoneHand").matches(f), Match::No);
}
