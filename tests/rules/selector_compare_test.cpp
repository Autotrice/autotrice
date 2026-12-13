/** @file selector_compare_test.cpp
 *  @brief W20-7 / W20-6: `namedX`, the generic `!` negation, `hasKeywordX`, `wasCastFromGraveyard`, and the `X` numeric
 *         comparisons (`cmcEQX`, `cmcLEX`, `cmcGEX`). Facts are made up; no card names from any set.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts named(const QString &name, int cmc = 3)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature", "Bear"};
    f.nameKnown = true;
    f.name = name;
    f.cmcKnown = true;
    f.cmc = cmc;
    f.keywordsKnown = true;
    f.tokenKnown = true;
    return f;
}

Match test(const QString &selector, const CardFacts &card, bool x = false, std::optional<int> bound = std::nullopt)
{
    ValidSelector s = ValidSelector::parse(selector, x);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    if (bound) {
        s.bindX(*bound);
    }
    return s.matches(card);
}
} // namespace

TEST(SelectorNamed, MatchesTheExactName)
{
    EXPECT_EQ(test("Creature.namedGrey Bear", named("Grey Bear")), Match::Yes);
    EXPECT_EQ(test("Creature.namedGrey Bear", named("Grey Wolf")), Match::No);
    EXPECT_EQ(test("Creature.namedGrey Bear", named("grey bear")), Match::No);
    EXPECT_EQ(test("Creature.namedGrey Bear,Creature.namedGrey Wolf", named("Grey Wolf")), Match::Yes);
}

TEST(SelectorNamed, UnreadableNameIsUnknownAndFaceDownIsNamedNothing)
{
    CardFacts unreadable = named("Grey Bear");
    unreadable.nameKnown = false;
    EXPECT_EQ(test("Creature.namedGrey Bear", unreadable), Match::Unknown);
    EXPECT_EQ(test("Creature.!namedGrey Bear", unreadable), Match::Unknown);
    CardFacts faceDown = unreadable;
    faceDown.nameless = true; // CR 708.2
    EXPECT_EQ(test("Creature.namedGrey Bear", faceDown), Match::No);
    EXPECT_EQ(test("Creature.!namedGrey Bear", faceDown), Match::Yes);
}

TEST(SelectorNamed, SplitCardHalfIsUnknown)
{
    EXPECT_EQ(test("Creature.namedFire", named("Fire // Ice")), Match::Unknown);
    EXPECT_EQ(test("Creature.namedFire // Ice", named("Fire // Ice")), Match::Yes);
    EXPECT_EQ(test("Creature.namedWater", named("Fire // Ice")), Match::No);
}

TEST(SelectorNegation, GenericBangNegatesAnySupportedProperty)
{
    CardFacts c = named("Grey Bear");
    c.tapped = true;
    EXPECT_EQ(test("Creature.!tapped", c), Match::No);
    EXPECT_EQ(test("Creature.!untapped", c), Match::Yes);
    EXPECT_EQ(test("Creature.!powerGE3", c), Match::Unknown); // power not known: stays Unknown
    c.keywords = {"Flying"};
    EXPECT_EQ(test("Creature.!withFlying", c), Match::No);
    EXPECT_EQ(test("Creature.!withReach", c), Match::Yes);
    EXPECT_EQ(test("Creature.!Bear", c), Match::No);
    EXPECT_EQ(test("Creature.!Elf", c), Match::Yes);
    EXPECT_EQ(test("Creature.!IsCommander", c), Match::Unknown); // commander flag not known
}

TEST(SelectorNegation, ChangelingIsEveryCreatureType)
{
    CardFacts c = named("Shifter");
    c.types = {"Creature", "Shapeshifter"};
    c.changeling = true;
    EXPECT_EQ(test("Creature.!Elf", c), Match::No);
    EXPECT_EQ(test("Creature.Elf", c), Match::Yes);
}

TEST(SelectorNegation, UnknownPropertiesAndXTestsStayUnsupported)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.!SomethingOdd").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEX", true).isSupported()); // X binding is read from the plain form
    EXPECT_FALSE(ValidSelector::parse("Creature.!!tapped").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!blockingSource", false, false, true).isSupported());
}

TEST(SelectorKeywordFlash, HasKeywordFlashReadsTheKeywordFact)
{
    CardFacts c = named("Grey Bear");
    c.keywords = {"Flash"};
    EXPECT_EQ(test("Card.hasKeywordFlash", c), Match::Yes);
    c.keywords = {"Flying"};
    EXPECT_EQ(test("Card.hasKeywordFlash", c), Match::No);
    c.keywordsIncomplete = true;
    EXPECT_EQ(test("Card.hasKeywordFlash", c), Match::Unknown);
    c.keywordsKnown = false;
    EXPECT_EQ(test("Card.hasKeywordFlash", c), Match::Unknown);
    EXPECT_EQ(test("Card.!hasKeywordFlash", c), Match::Unknown);
    EXPECT_EQ(ValidSelector::parse("Card.hasKeywordFlash").keywordsRead(), QStringList{"Flash"});
}

TEST(SelectorCastFromGraveyard, ReadsTheCastZone)
{
    CardFacts c = named("Grey Bear");
    EXPECT_EQ(test("Card.wasCastFromGraveyard", c), Match::Unknown); // the server never saw it cast
    c.castFromKnown = true;
    c.castFromZone = "grave";
    EXPECT_EQ(test("Card.wasCastFromGraveyard", c), Match::Yes);
    EXPECT_EQ(test("Card.!wasCastFromGraveyard", c), Match::No);
    c.castFromZone = "hand";
    EXPECT_EQ(test("Card.wasCastFromGraveyard", c), Match::No);
    EXPECT_EQ(test("Card.!wasCastFromGraveyard", c), Match::Yes);
}

TEST(SelectorXCompare, CmcEqLeGeAgainstX)
{
    const CardFacts c = named("Grey Bear", 3);
    EXPECT_EQ(test("Card.cmcEQX", c, true, 3), Match::Yes);
    EXPECT_EQ(test("Card.cmcEQX", c, true, 2), Match::No);
    EXPECT_EQ(test("Card.cmcLEX", c, true, 3), Match::Yes);
    EXPECT_EQ(test("Card.cmcLEX", c, true, 2), Match::No);
    EXPECT_EQ(test("Card.cmcGEX", c, true, 3), Match::Yes);
    EXPECT_EQ(test("Card.cmcGEX", c, true, 4), Match::No);
    EXPECT_EQ(test("Card.cmcEQX", c, true), Match::Unknown); // X not bound
    CardFacts noCmc = c;
    noCmc.cmcKnown = false;
    EXPECT_EQ(test("Card.cmcEQX", noCmc, true, 3), Match::Unknown);
    EXPECT_FALSE(ValidSelector::parse("Card.cmcEQX").isSupported()); // a caller that can't read X refuses it
}
