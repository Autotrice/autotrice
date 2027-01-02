// Shares<Attr>, ChosenMode and Paired
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
using rules_test::supported;
} // namespace

TEST(ValidSharesPairedSpecTest, ChosenCardAndImprintedRefsAreSupported)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.sharesNameWith ChosenCard"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.doesNotShareNameWith Imprinted"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.sharesCreatureTypeWith ChosenCard"));
}

TEST(ValidSharesPairedSpecTest, UnreadableRefsStayRefused)
{
    // Shares-with resolves memory references (`Remembered`) at resolution, so it parses.
    EXPECT_TRUE(ValidSelector::parse("Creature.sharesNameWith Remembered").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.ChosenMode").isSupported());
}

TEST(ValidSharesPairedSpecTest, PairedAndChosenModeParse)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.Paired").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.PairedWith").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!Paired").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.Self+ChosenModeKhans").isSupported());
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.Paired"));
}

TEST(ValidSharesPairedSpecTest, PairedMatchesOnlyARecordedPair)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    const ValidSelector paired = ValidSelector::parse("Creature.Paired");
    const ValidSelector with = ValidSelector::parse("Creature.PairedWith");
    EXPECT_EQ(paired.matches(f), Match::Unknown); // a pair made by hand is invisible
    EXPECT_EQ(with.matches(f), Match::Unknown);
    f.paired = true;
    EXPECT_EQ(paired.matches(f), Match::Yes);
    EXPECT_EQ(with.matches(f), Match::Unknown); // paired, but with whom?
    f.pairedWithSource = true;
    EXPECT_EQ(with.matches(f), Match::Yes);
}

TEST(ValidSharesPairedSpecTest, ChosenModeMatchesTheSourcesMode)
{
    const ValidSelector khans = ValidSelector::parse("Card.ChosenModeKhans");
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Enchantment"};
    EXPECT_EQ(khans.matches(f), Match::Unknown); // facts built without a source
    f.sourceChosenModeKnown = true;
    EXPECT_EQ(khans.matches(f), Match::No); // nothing chosen yet
    f.mutableCold().sourceChosenMode = "Khans";
    EXPECT_EQ(khans.matches(f), Match::Yes);
    f.mutableCold().sourceChosenMode = "Dragons";
    EXPECT_EQ(khans.matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Card.ChosenModeDragons").matches(f), Match::Yes);
}

TEST(ValidSharesPairedSpecTest, GenericChoiceMayRecordItsMode)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ GenericChoice | Choices$ A,B | SetChosenMode$ True\n"
        "SVar:A:DB$ Nothing\nSVar:B:DB$ Nothing\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}

TEST(ValidSharesPairedSpecTest, TargetedAndTriggeredCardRefs)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.sharesNameWith Targeted").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.doesNotShareNameWith TriggeredCard").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.sharesCardTypeWith Targeted").isSupported());
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature", "Bear"};
    f.nameKnown = true;
    f.name = "Twin";
    const ValidSelector name = ValidSelector::parse("Creature.sharesNameWith Targeted");
    EXPECT_EQ(name.matches(f), Match::Unknown);
    f.mutableCold().targetedNames.known = true;
    f.mutableCold().targetedNames.names = {"Twin"};
    EXPECT_EQ(name.matches(f), Match::Yes);
    f.mutableCold().targetedNames.names = {"Other"};
    EXPECT_EQ(name.matches(f), Match::No);
    const ValidSelector cardType = ValidSelector::parse("Card.sharesCardTypeWith TriggeredCard");
    EXPECT_EQ(cardType.matches(f), Match::Unknown);
    f.mutableCold().triggeredCardTypeRef.known = true;
    f.mutableCold().triggeredCardTypeRef.types = {"Land"};
    EXPECT_EQ(cardType.matches(f), Match::No);
    f.mutableCold().triggeredCardTypeRef.types = {"Creature", "Wolf"};
    EXPECT_EQ(cardType.matches(f), Match::Yes);
}

TEST(ValidSharesPairedSpecTest, MatchesChosenCardNames)
{
    const ValidSelector s = ValidSelector::parse("Creature.sharesNameWith ChosenCard");
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.nameKnown = true;
    f.name = "Twin";
    EXPECT_EQ(s.matches(f), Match::Unknown); // reference not supplied
    f.mutableCold().chosenCardNames.known = true;
    f.mutableCold().chosenCardNames.names = {"Twin"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.mutableCold().chosenCardNames.names = {"Other"};
    EXPECT_EQ(s.matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.doesNotShareNameWith ChosenCard").matches(f), Match::Yes);
}

TEST(ValidSharesPairedSpecTest, MatchesImprintedCreatureTypes)
{
    const ValidSelector s = ValidSelector::parse("Creature.sharesCreatureTypeWith Imprinted");
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature", "Bear"};
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.mutableCold().imprintedTypeRef.known = true;
    f.mutableCold().imprintedTypeRef.types = {"Creature", "Bear", "Wolf"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.mutableCold().imprintedTypeRef.types = {"Creature", "Wolf"};
    EXPECT_EQ(s.matches(f), Match::No);
    f.mutableCold().imprintedTypeRef.typesMutable = true;
    EXPECT_EQ(s.matches(f), Match::Unknown);
}
