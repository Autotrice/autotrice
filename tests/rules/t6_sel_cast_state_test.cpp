// t6-sel-cast-state: the cast-record flags a Valid$ selector reads on a card (the second pass over the
// t5a-sel-cast-state props). Scripts are made-up cards.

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
    for (const char *form : {"Card.CostsHybridMana", "Card.CostsPhyrexianMana", "Card.ManaCostPartialBlue",
                             "Card.!CostsHybridMana"}) {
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
