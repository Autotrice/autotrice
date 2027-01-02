// The cast-record flags a Valid$ selector reads on a card (the second pass over the
// cast-state props). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}

Match match(const char *form, const CardFacts &facts)
{
    return ValidSelector::parse(form).matches(facts);
}
} // namespace

// --- mana-cost shape props -------------------------------------------------------------------

TEST(T6SelCastState, ManaCostShapePropsParse)
{
    for (const char *form :
         {"Card.CostsHybridMana", "Card.CostsPhyrexianMana", "Card.ManaCostPartialBlue", "Card.!CostsHybridMana"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
}

TEST(T6SelCastState, HybridManaReadsTheCost)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.CostsHybridMana", f), Match::Unknown);
    f.manaCostKnown = true;
    f.manaCost = QStringLiteral("1 W");
    EXPECT_EQ(match("Card.CostsHybridMana", f), Match::No);
    f.manaCost = QStringLiteral("1 W/U");
    EXPECT_EQ(match("Card.CostsHybridMana", f), Match::Yes);
    EXPECT_EQ(match("Card.!CostsHybridMana", f), Match::No);
    // A twobrid symbol ({2/W}) is a hybrid symbol too.
    f.manaCost = QStringLiteral("2/W");
    EXPECT_EQ(match("Card.CostsHybridMana", f), Match::Yes);
}

TEST(T6SelCastState, PhyrexianManaReadsTheCost)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.CostsPhyrexianMana", f), Match::Unknown);
    f.manaCostKnown = true;
    f.manaCost = QStringLiteral("1 U");
    EXPECT_EQ(match("Card.CostsPhyrexianMana", f), Match::No);
    f.manaCost = QStringLiteral("1 U/P");
    EXPECT_EQ(match("Card.CostsPhyrexianMana", f), Match::Yes);
    EXPECT_EQ(match("Card.!CostsPhyrexianMana", f), Match::No);
}

TEST(T6SelCastState, PartialBlueCountsEveryBlueSymbol)
{
    CardFacts f = creature();
    EXPECT_EQ(match("Card.ManaCostPartialBlue", f), Match::Unknown);
    f.manaCostKnown = true;
    f.manaCost = QStringLiteral("2 R");
    EXPECT_EQ(match("Card.ManaCostPartialBlue", f), Match::No);
    f.manaCost = QStringLiteral("1 U");
    EXPECT_EQ(match("Card.ManaCostPartialBlue", f), Match::Yes);
    // A hybrid symbol with blue in it is a blue mana symbol.
    f.manaCost = QStringLiteral("1 W/U");
    EXPECT_EQ(match("Card.ManaCostPartialBlue", f), Match::Yes);
}

// --- colour-source props ---------------------------------------------------------------------

TEST(T6SelCastState, ColorSourceIsTheColour)
{
    CardFacts f = creature();
    f.colorsKnown = true;
    f.colors = {QStringLiteral("Red")};
    EXPECT_EQ(match("Card.RedSource", f), Match::Yes);
    EXPECT_EQ(match("Card.BlueSource", f), Match::No);
    EXPECT_EQ(match("Card.!RedSource", f), Match::No);
}

TEST(T6SelCastState, ColorSourceUnknownWithoutColours)
{
    const CardFacts f = creature();
    EXPECT_EQ(match("Card.RedSource", f), Match::Unknown);
    EXPECT_EQ(match("Card.!RedSource", f), Match::Unknown);
}

TEST(T6SelCastState, ColorSourceCombinesWithOtherProps)
{
    CardFacts f = creature();
    f.colorsKnown = true;
    f.colors = {QStringLiteral("Red")};
    f.youControlKnown = true;
    f.youControl = true;
    EXPECT_EQ(match("Card.RedSource+YouCtrl", f), Match::Yes);
    f.youControl = false;
    EXPECT_EQ(match("Card.RedSource+YouCtrl", f), Match::No);
}

// --- CastSa Spell.<prop> ---------------------------------------------------------------------

TEST(T6SelCastState, CastSaPrefixDelegatesToTheInnerProp)
{
    for (const char *form : {"Card.CastSa Spell.ManaSpent EQ0", "Card.!CastSa Spell.ManaSpent EQ0"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
    CardFacts f = creature();
    EXPECT_EQ(match("Card.CastSa Spell.ManaSpent EQ0", f), Match::Unknown); // no payment recorded
    f.mutableCold().manaSpent = {0, 0, 0, 0, 0, 0};
    EXPECT_EQ(match("Card.CastSa Spell.ManaSpent EQ0", f), Match::Yes);
    EXPECT_EQ(match("Card.!CastSa Spell.ManaSpent EQ0", f), Match::No);
    f.mutableCold().manaSpent = {1, 0, 0, 0, 0, 0};
    EXPECT_EQ(match("Card.CastSa Spell.ManaSpent EQ0", f), Match::No);
}

TEST(T6SelCastState, CastSaManaFromReadsTheSpentProvenance)
{
    for (const char *form : {"Card.CastSa Spell.ManaFromTreasure", "Card.CastSa Spell.ManaFromArtifact",
                             "Card.CastSa Spell.ManaFromCreature", "Card.CastSa Spell.ManaFromCreature_2"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
    }
    CardFacts f = creature();
    EXPECT_EQ(match("Card.CastSa Spell.ManaFromTreasure", f), Match::Unknown);
    f.spentFromKnown = true;
    // Treasure between 1 and 1, Artifact between 0 and 0.
    f.mutableCold().spentFromLow[0] = 1;
    f.mutableCold().spentFromHigh[0] = 1;
    EXPECT_EQ(match("Card.CastSa Spell.ManaFromTreasure", f), Match::Yes);
    EXPECT_EQ(match("Card.CastSa Spell.ManaFromTreasure_2", f), Match::No);
    EXPECT_EQ(match("Card.CastSa Spell.ManaFromArtifact", f), Match::No);
    // A range that straddles 2 is unknown, not a guess.
    f.mutableCold().spentFromLow[0] = 1;
    f.mutableCold().spentFromHigh[0] = 3;
    EXPECT_EQ(match("Card.CastSa Spell.ManaFromTreasure_2", f), Match::Unknown);
}

TEST(T6SelCastState, CastSaAltCostKinds)
{
    for (const char *form : {"Card.CastSa Spell.Mayhem", "Card.CastSa Spell.Warp", "Card.!CastSa Spell.Mayhem"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
    }
    CardFacts f = creature();
    EXPECT_EQ(match("Card.CastSa Spell.Mayhem", f), Match::Unknown);
    f.altCostKindKnown = true;
    EXPECT_EQ(match("Card.CastSa Spell.Mayhem", f), Match::No);
    f.mutableCold().altCostKind = QStringLiteral("Mayhem");
    EXPECT_EQ(match("Card.CastSa Spell.Mayhem", f), Match::Yes);
    EXPECT_EQ(match("Card.!CastSa Spell.Mayhem", f), Match::No);
    EXPECT_EQ(match("Card.CastSa Spell.Warp", f), Match::No);
}

TEST(T6SelCastState, ProwledSneakedSpectacleReadTheAltCostKind)
{
    for (const char *form : {"Card.prowled", "Card.sneaked", "Card.spectacle"}) {
        EXPECT_TRUE(ValidSelector::parse(form).isSupported()) << form;
    }
    CardFacts f = creature();
    EXPECT_EQ(match("Card.prowled", f), Match::Unknown);
    f.altCostKindKnown = true;
    f.mutableCold().altCostKind = QStringLiteral("Prowl");
    EXPECT_EQ(match("Card.prowled", f), Match::Yes);
    EXPECT_EQ(match("Card.sneaked", f), Match::No);
    f.mutableCold().altCostKind = QStringLiteral("Sneak");
    EXPECT_EQ(match("Card.sneaked", f), Match::Yes);
    EXPECT_EQ(match("Card.prowled", f), Match::No);
}

TEST(T6SelCastState, SecondSpellCastThisTurnReadsTheCastNumber)
{
    EXPECT_TRUE(ValidSelector::parse("Card.SecondSpellCastThisTurn").isSupported());
    CardFacts f = creature();
    EXPECT_EQ(match("Card.SecondSpellCastThisTurn", f), Match::Unknown);
    f.castNumberThisTurnKnown = true;
    f.mutableCold().castNumberThisTurn = 1;
    EXPECT_EQ(match("Card.SecondSpellCastThisTurn", f), Match::No);
    f.mutableCold().castNumberThisTurn = 2;
    EXPECT_EQ(match("Card.SecondSpellCastThisTurn", f), Match::Yes);
    f.mutableCold().castNumberThisTurn = 3;
    EXPECT_EQ(match("Card.SecondSpellCastThisTurn", f), Match::No);
}
