/** @file selector_compare_test.cpp
 *  @brief `namedX`, the generic `!` negation, `hasKeywordX`, `wasCastFromGraveyard`, and the `X` numeric
 *         comparisons (`cmcEQX`, `cmcLEX`, `cmcGEX`). Facts are made up; no card names from any set.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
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
    ValidSelector s = ValidSelector::parse(selector, {.allowX = x});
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
    EXPECT_TRUE(
        ValidSelector::parse("Creature.!cmcLEX", {.allowX = true}).isSupported()); // binds X like the plain form
    EXPECT_FALSE(ValidSelector::parse("Creature.!cmcLEX").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!!tapped").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.!blockingSource", {.allowCombatRefs = true}).isSupported());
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
    c.mutableCold().castFromZone = "grave";
    EXPECT_EQ(test("Card.wasCastFromGraveyard", c), Match::Yes);
    EXPECT_EQ(test("Card.!wasCastFromGraveyard", c), Match::No);
    c.mutableCold().castFromZone = "hand";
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

TEST(SelectorBaseStats, BasePowerAndToughnessIgnoreCurrentPT)
{
    CardFacts c = named("Grey Bear");
    c.powerKnown = true;
    c.power = 5; // pumped
    c.toughness = 5;
    c.basePowerKnown = true;
    c.basePower = 1;
    c.baseToughness = 2;
    EXPECT_EQ(test("Creature.basePowerEQ1", c), Match::Yes);
    EXPECT_EQ(test("Creature.basePowerGT1", c), Match::No);
    EXPECT_EQ(test("Creature.basePowerLE1", c), Match::Yes);
    EXPECT_EQ(test("Creature.baseToughnessEQ2", c), Match::Yes);
    EXPECT_EQ(test("Creature.baseToughnessLT2", c), Match::No);
    EXPECT_EQ(test("Creature.basePowerEQ1+baseToughnessEQ2", c), Match::Yes);
    EXPECT_EQ(test("Creature.!basePowerEQ1", c), Match::No);
    EXPECT_EQ(test("Creature.powerEQ1", c), Match::No); // the current power is a different stat
    EXPECT_EQ(test("Creature.baseToughnessEQX", c, true, 2), Match::Yes);
    EXPECT_EQ(test("Creature.baseToughnessEQX", c, true), Match::Unknown); // X not bound
    c.basePowerKnown = false;                                              // */* or no printed P/T
    EXPECT_EQ(test("Creature.basePowerEQ1", c), Match::Unknown);
}

TEST(SelectorNumColors, CountsTheCardsColours)
{
    CardFacts c = named("Grey Bear");
    c.colorsKnown = true;
    c.colors = {"White", "Blue"};
    EXPECT_EQ(test("Card.numColorsEQ2", c), Match::Yes);
    EXPECT_EQ(test("Card.numColorsGE3", c), Match::No);
    EXPECT_EQ(test("Card.numColorsLT3", c), Match::Yes);
    EXPECT_EQ(test("Card.numColorsGT1", c), Match::Yes);
    EXPECT_EQ(test("Card.numColorsLE1", c), Match::No);
    EXPECT_EQ(test("Card.numColorsEQX", c, true, 2), Match::Yes);
    c.colors.clear();
    EXPECT_EQ(test("Card.numColorsEQ0", c), Match::Yes);
    c.colorsKnown = false;
    EXPECT_EQ(test("Card.numColorsEQ0", c), Match::Unknown);
}

namespace
{
QStringList reasonsOf(const char *ability, const char *svars = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:X G\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList{QStringLiteral("none")} : s.abilities[0].reasons;
}
const char *kDigX = "DigUntil | Valid$ Creature.cmcEQX | FoundDestination$ Hand | RevealedDestination$ Graveyard";
const char *kChooseX = "ChooseCard | Choices$ Creature.YouCtrl+powerLEX | Defined$ You | ChoiceZone$ Battlefield";
} // namespace

TEST(SelectorXConsumers, DigUntilAndChooseCardReadXFromPaidXOrSourcePower)
{
    EXPECT_TRUE(reasonsOf(kDigX, "SVar:X:Count$xPaid\n").isEmpty());
    EXPECT_TRUE(reasonsOf(kDigX, "SVar:X:Count$CardPower\n").isEmpty());
    EXPECT_TRUE(reasonsOf(kDigX, "SVar:X:Count$CardToughness\n").isEmpty());
    EXPECT_TRUE(reasonsOf(kChooseX, "SVar:X:Count$xPaid\n").isEmpty());
    EXPECT_TRUE(reasonsOf(kChooseX, "SVar:X:Count$CardPower\n").isEmpty());
}

TEST(SelectorXConsumers, UnreadableXStaysRefusedNamingTheStatTest)
{
    // No SVar X at all, and an X the resolve cannot read.
    EXPECT_TRUE(reasonsOf(kDigX).contains(QStringLiteral("valid:cmcEQX")));
    EXPECT_TRUE(reasonsOf(kDigX, "SVar:X:Nonsense$Unreadable\n").contains(QStringLiteral("valid:cmcEQX")));
    EXPECT_TRUE(reasonsOf(kChooseX).contains(QStringLiteral("valid:powerLEX")));
    EXPECT_TRUE(reasonsOf(kChooseX, "SVar:X:Nonsense$Unreadable\n").contains(QStringLiteral("valid:powerLEX")));
}

TEST(SelectorXConsumers, NewStatsNeedNoSVar)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.basePowerEQ1+baseToughnessEQ1+Other+YouCtrl").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.numColorsGE2").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.numColorsGEX").isSupported()); // X needs a caller that binds it
    EXPECT_TRUE(ValidSelector::parse("Card.numColorsGEX", {.allowX = true}).isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.numColorsNE2").isSupported());  // NE automated
    EXPECT_FALSE(ValidSelector::parse("Card.numColorsZZ2").isSupported()); // an unknown operator stays refused
    EXPECT_FALSE(ValidSelector::parse("Card.basePowerEQ").isSupported());
}
