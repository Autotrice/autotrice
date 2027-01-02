// Set-relative selector properties. `leastPower` (the mirror of greatestPower),
// `MostProminentColor <color>` and `SharesColorWith MostProminentColor` (the most common colours among the
// battlefield permanents), `AllColors`, `sharesLandTypeWith` and `SharesCMCWith <reference>` (with
// greatestRememberedCMC) read one board read or one reference set, filled by the server.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts makeCard(const QStringList &types = {"Creature", "Bear"})
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.nameKnown = true;
    f.name = QStringLiteral("Test Bear");
    f.powerKnown = true;
    f.power = 2;
    f.toughness = 2;
    f.cmcKnown = true;
    f.cmc = 2;
    f.colorsKnown = true;
    f.colors = {"Green"};
    return f;
}

Match test(const char *text, const CardFacts &card)
{
    return ValidSelector::parse(QString::fromLatin1(text)).matches(card);
}

bool supported(const char *text)
{
    return ValidSelector::parse(QString::fromLatin1(text)).isSupported();
}
} // namespace

TEST(SuperlativeShares, AllColors)
{
    for (const char *sel : {"Card.AllColors", "Card.!AllColors", "Permanent.AllColors+YouCtrl"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }
    CardFacts f = makeCard();
    f.colors = {"White", "Blue", "Black", "Red", "Green"};
    EXPECT_EQ(test("Card.AllColors", f), Match::Yes);
    EXPECT_EQ(test("Card.!AllColors", f), Match::No);
    f.colors.removeLast();
    EXPECT_EQ(test("Card.AllColors", f), Match::No);
    EXPECT_EQ(test("Card.!AllColors", f), Match::Yes);
    f.colorsKnown = false;
    EXPECT_EQ(test("Card.AllColors", f), Match::Unknown);
    EXPECT_EQ(test("Card.!AllColors", f), Match::Unknown); // negation keeps Unknown
}

TEST(SuperlativeShares, SharesLandTypeWith)
{
    for (const char *sel :
         {"Card.sharesLandTypeWith", "Card.!sharesLandTypeWith Remembered", "Land.sharesLandTypeWith TriggeredCard"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }

    CardFacts forest = makeCard({"Land", "Forest"});
    EXPECT_EQ(test("Card.sharesLandTypeWith Remembered", forest), Match::Unknown); // no reference supplied
    forest.mutableCold().rememberedRef.types.known = true;
    forest.mutableCold().rememberedRef.types.types = {"Land", "Island"};
    EXPECT_EQ(test("Card.sharesLandTypeWith Remembered", forest), Match::No);
    forest.mutableCold().rememberedRef.types.types = {"Land", "Forest"};
    EXPECT_EQ(test("Card.sharesLandTypeWith Remembered", forest), Match::Yes);
    EXPECT_EQ(test("Card.!sharesLandTypeWith Remembered", forest), Match::No);

    // Only land subtypes are shared: a creature subtype (Bear) or a card type (Creature) is not a land type.
    CardFacts bear = makeCard({"Creature", "Bear"});
    bear.mutableCold().rememberedRef.types.known = true;
    bear.mutableCold().rememberedRef.types.types = {"Creature", "Bear"};
    EXPECT_EQ(test("Card.sharesLandTypeWith Remembered", bear), Match::No);

    // Unreadable types on either side stay Unknown, never a match.
    forest.mutableCold().rememberedRef.types.known = false;
    EXPECT_EQ(test("Card.sharesLandTypeWith Remembered", forest), Match::Unknown);
}

TEST(SuperlativeShares, LeastPower)
{
    EXPECT_TRUE(supported("Creature.leastPower"));
    EXPECT_TRUE(supported("Creature.!leastPower"));
    EXPECT_TRUE(supported("Creature.leastPowerControlledByYou"));
    EXPECT_FALSE(supported("Creature.leastPowerControlledByBogus"));

    CardFacts smallest = makeCard();
    smallest.power = 1;
    EXPECT_EQ(test("Creature.leastPower", smallest), Match::Unknown); // no board read
    smallest.mutableBoardRead().powerExtremes.allKnown = true;
    smallest.mutableBoardRead().powerExtremes.allMin = 1;
    EXPECT_EQ(test("Creature.leastPower", smallest), Match::Yes);
    // A tie for the least power matches too: only a strictly smaller creature fails.
    CardFacts tied = smallest;
    tied.power = 3;
    tied.mutableBoardRead().powerExtremes.allMin = 1;
    EXPECT_EQ(test("Creature.leastPower", tied), Match::No);
    tied.mutableBoardRead().powerExtremes.allMin = 3;
    EXPECT_EQ(test("Creature.leastPower", tied), Match::Yes);
    // A greater minimum read makes a card No even when the rest is unknown.
    tied.mutableBoardRead().powerExtremes.allKnown = false;
    tied.mutableBoardRead().powerExtremes.allMin = 1;
    EXPECT_EQ(test("Creature.leastPower", tied), Match::No);
    tied.mutableBoardRead().powerExtremes.allMin = 3;
    EXPECT_EQ(test("Creature.leastPower", tied), Match::Unknown);
    // Negation keeps Unknown.
    EXPECT_EQ(test("Creature.!leastPower", tied), Match::Unknown);
}

TEST(SuperlativeShares, MostProminentColor)
{
    for (const char *sel :
         {"Card.MostProminentColor blue", "Card.!MostProminentColor blue", "Card.MostProminentColor Black",
          "Card.SharesColorWith MostProminentColor", "Card.!SharesColorWith MostProminentColor"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }
    EXPECT_FALSE(supported("Card.MostProminentColor bogus"));

    CardFacts f = makeCard();
    f.colors = {"Blue", "Red"};
    EXPECT_EQ(test("Card.MostProminentColor blue", f), Match::Unknown); // no board read
    f.mutableBoardRead().boardSummary.known = true;
    f.mutableBoardRead().boardSummary.mostProminentColors = {"Blue"};
    EXPECT_EQ(test("Card.MostProminentColor blue", f), Match::Yes);
    EXPECT_EQ(test("Card.MostProminentColor red", f), Match::No);
    EXPECT_EQ(test("Card.!MostProminentColor red", f), Match::Yes);
    // A tie: every tied colour is prominent.
    f.mutableBoardRead().boardSummary.mostProminentColors = {"Blue", "Green"};
    EXPECT_EQ(test("Card.MostProminentColor green", f), Match::Yes);

    // SharesColorWith MostProminentColor: the card shares a colour with the most prominent ones.
    EXPECT_EQ(test("Card.SharesColorWith MostProminentColor", f), Match::Yes);
    f.colors = {"White"};
    EXPECT_EQ(test("Card.SharesColorWith MostProminentColor", f), Match::No);
    f.colorsKnown = false;
    EXPECT_EQ(test("Card.SharesColorWith MostProminentColor", f), Match::Unknown);
}

TEST(SuperlativeShares, SharesCMCWith)
{
    for (const char *sel : {"Card.SharesCMCWith", "Card.SharesCMCWith Self", "Card.!SharesCMCWith Imprinted",
                            "Card.SharesCMCWith TriggeredCard", "Card.SharesCMCWith Discarded",
                            "Card.SharesCMCWith Remembered", "Card.SharesCMCWith Exiled"}) {
        EXPECT_TRUE(supported(sel)) << sel;
    }

    CardFacts f = makeCard();
    f.cmc = 3;
    EXPECT_EQ(test("Card.SharesCMCWith Imprinted", f), Match::Unknown); // no reference supplied
    f.mutableCold().imprintedNames.manaValues.known = true;
    f.mutableCold().imprintedNames.manaValues.values = {3};
    EXPECT_EQ(test("Card.SharesCMCWith Imprinted", f), Match::Yes);
    f.cmc = 4;
    EXPECT_EQ(test("Card.SharesCMCWith Imprinted", f), Match::No);
    EXPECT_EQ(test("Card.!SharesCMCWith Imprinted", f), Match::Yes);

    // A partial reference can still answer Yes, like a partially known name set; No needs it all.
    f.cmc = 3;
    f.mutableCold().imprintedNames.manaValues.known = false;
    EXPECT_EQ(test("Card.SharesCMCWith Imprinted", f), Match::Yes);
    f.cmc = 4;
    EXPECT_EQ(test("Card.SharesCMCWith Imprinted", f), Match::Unknown);

    // The memory sets and the trigger's card carry their own mana values.
    f.cmc = 2;
    f.mutableCold().rememberedRef.names.manaValues.known = true;
    f.mutableCold().rememberedRef.names.manaValues.values = {2, 5};
    EXPECT_EQ(test("Card.SharesCMCWith Remembered", f), Match::Yes);
    f.mutableCold().discardedRef.names.manaValues.known = true;
    f.mutableCold().discardedRef.names.manaValues.values = {1};
    EXPECT_EQ(test("Card.SharesCMCWith Discarded", f), Match::No);
    f.mutableCold().triggeredCardNames.manaValues.known = true;
    f.mutableCold().triggeredCardNames.manaValues.values = {7};
    EXPECT_EQ(test("Card.SharesCMCWith TriggeredCard", f), Match::No);

    // An unreadable candidate CMC is Unknown whatever the references say.
    f.cmcKnown = false;
    EXPECT_EQ(test("Card.SharesCMCWith Remembered", f), Match::Unknown);
}

TEST(SuperlativeShares, GreatestRememberedCMC)
{
    EXPECT_TRUE(supported("Card.greatestRememberedCMC"));
    EXPECT_TRUE(supported("Card.greatestRememberedCMC+YouOwn"));
    EXPECT_TRUE(supported("Card.!greatestRememberedCMC"));

    CardFacts f = makeCard();
    f.cmc = 5;
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::Unknown); // no remembered set
    f.rememberedKnown = true;
    f.isRemembered = true;
    f.mutableCold().rememberedRef.names.manaValues.known = true;
    f.mutableCold().rememberedRef.names.manaValues.values = {2, 5};
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::Yes); // ties are greatest too
    f.cmc = 4;
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::No);
    EXPECT_EQ(test("Card.!greatestRememberedCMC", f), Match::Yes);
    // A card outside the remembered set never matches, however large its mana value (Forge filters the set first).
    f.cmc = 9;
    f.isRemembered = false;
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::No);
    f.isRemembered = true;
    f.cmc = 4;
    // A partially known set can still say No (a greater value was read), but never Yes.
    f.mutableCold().rememberedRef.names.manaValues.known = false;
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::No);
    f.cmc = 6;
    EXPECT_EQ(test("Card.greatestRememberedCMC", f), Match::Unknown);
}
