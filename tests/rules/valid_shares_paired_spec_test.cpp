// E3: shares<Attr>, ChosenMode and Paired: E3: shares<Attr>, ChosenMode and Paired
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ValidSharesPairedSpecTest, ChosenCardAndImprintedRefsAreSupported)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.sharesNameWith ChosenCard"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.doesNotShareNameWith Imprinted"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.sharesCreatureTypeWith ChosenCard"));
}

TEST(ValidSharesPairedSpecTest, UnreadableRefsStayRefused)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.sharesNameWith Targeted").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.sharesNameWith TriggeredCard").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.Paired").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.PairedWith").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.ChosenMode").isSupported());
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
    f.chosenCardNames.known = true;
    f.chosenCardNames.names = {"Twin"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.chosenCardNames.names = {"Other"};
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
    f.imprintedTypeRef.known = true;
    f.imprintedTypeRef.types = {"Creature", "Bear", "Wolf"};
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.imprintedTypeRef.types = {"Creature", "Wolf"};
    EXPECT_EQ(s.matches(f), Match::No);
    f.imprintedTypeRef.typesMutable = true;
    EXPECT_EQ(s.matches(f), Match::Unknown);
}
