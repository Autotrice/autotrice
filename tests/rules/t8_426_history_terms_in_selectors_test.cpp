#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
/// A creature's facts with the combat-damage history record filled the way the server fills it.
CardFacts combatCard(bool known, bool dealtAny, bool toCreatureKnown, bool dealtToCreature)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.dealtCombatDamageByKnown = known;
    f.dealtCombatDamageByThisTurn = dealtAny;
    f.dealtCombatDamageToCreatureKnown = toCreatureKnown;
    f.dealtCombatDamageToCreatureThisTurn = dealtToCreature;
    return f;
}
} // namespace

// The card scripts: Thirsting Axe (`Card.EquippedBy+!dealtCombatDamageThisTurn Creature`), Ruric Thar
// (`Card.!dealtCombatDamagetoAny`) and Myr Welder (`Card.IsImprinted+ExiledWithSource`).
TEST(HistoryTermsInSelectors, Supported)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.dealtCombatDamageThisTurn").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.dealtCombatDamageThisTurn Creature").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!dealtCombatDamageThisTurn Creature").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.dealtCombatDamagetoAny").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.!dealtCombatDamagetoAny").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.IsImprinted+ExiledWithSource").isSupported());
    // The glued recipient selector reads a creature or (t8-700) a player.
    EXPECT_TRUE(ValidSelector::parse("Card.dealtCombatDamageThisTurn Player").isSupported());
}

TEST(HistoryTermsInSelectors, CombatDamageMatches)
{
    const ValidSelector dealt = ValidSelector::parse("Creature.dealtCombatDamageThisTurn");
    EXPECT_EQ(dealt.matches(combatCard(true, true, true, false)), Match::Yes);
    EXPECT_EQ(dealt.matches(combatCard(true, false, true, false)), Match::No);
    EXPECT_EQ(dealt.matches(combatCard(false, false, false, false)), Match::Unknown);

    const ValidSelector any = ValidSelector::parse("Card.dealtCombatDamagetoAny");
    EXPECT_EQ(any.matches(combatCard(true, true, true, false)), Match::Yes);
    EXPECT_EQ(any.matches(combatCard(true, false, true, false)), Match::No);
    EXPECT_EQ(any.matches(combatCard(false, false, false, false)), Match::Unknown);

    const ValidSelector toCreature = ValidSelector::parse("Card.dealtCombatDamageThisTurn Creature");
    EXPECT_EQ(toCreature.matches(combatCard(true, true, true, true)), Match::Yes);
    EXPECT_EQ(toCreature.matches(combatCard(true, true, true, false)), Match::No);
    // A recipient whose type was unreadable leaves the creature form unanswerable, not "no".
    EXPECT_EQ(toCreature.matches(combatCard(true, true, false, false)), Match::Unknown);
}

TEST(HistoryTermsInSelectors, NegatedCombatDamage)
{
    const ValidSelector none = ValidSelector::parse("Card.!dealtCombatDamagetoAny");
    EXPECT_EQ(none.matches(combatCard(true, true, true, false)), Match::No);
    EXPECT_EQ(none.matches(combatCard(true, false, true, false)), Match::Yes);
    EXPECT_EQ(none.matches(combatCard(false, false, false, false)), Match::Unknown);

    const ValidSelector noneToCreature = ValidSelector::parse("Card.!dealtCombatDamageThisTurn Creature");
    EXPECT_EQ(noneToCreature.matches(combatCard(true, true, true, true)), Match::No);
    EXPECT_EQ(noneToCreature.matches(combatCard(true, true, true, false)), Match::Yes);
    EXPECT_EQ(noneToCreature.matches(combatCard(true, true, false, false)), Match::Unknown);
}

TEST(HistoryTermsInSelectors, ImprintedExiledWithSource)
{
    const ValidSelector s = ValidSelector::parse("Card.IsImprinted+ExiledWithSource");
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Artifact"};
    // Neither the imprint record nor the exile record is known yet.
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.imprintedKnown = true;
    f.isImprinted = true;
    // Imprinted, but where it sits is not known.
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.exiledWithSourceKnown = true;
    f.exiledWithSource = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.isImprinted = false;
    f.exiledWithSource = false;
    EXPECT_EQ(s.matches(f), Match::No);
}
