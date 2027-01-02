// Double agenda: the two secret names are both read by `NamedCard` (Summoner's Bond style triggers).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts facts(const QString &name)
{
    CardFacts f;
    f.nameKnown = true;
    f.name = name;
    f.sourceChosenKnown = true;
    f.mutableCold().sourceChosenName = "Made Up One";
    f.mutableCold().sourceChosenNames = {"Made Up One", "Made Up Two"};
    return f;
}
} // namespace

TEST(DoubleAgenda, NamedCardMatchesEitherOfTheTwoNames)
{
    const ValidSelector sel = ValidSelector::parse("Creature.NamedCard");
    CardFacts one = facts("Made Up One");
    one.typesKnown = true;
    one.types = {"Creature"};
    CardFacts two = facts("Made Up Two");
    two.typesKnown = true;
    two.types = {"Creature"};
    CardFacts other = facts("Made Up Three");
    other.typesKnown = true;
    other.types = {"Creature"};
    EXPECT_EQ(sel.matches(one), Match::Yes);
    EXPECT_EQ(sel.matches(two), Match::Yes);
    EXPECT_EQ(sel.matches(other), Match::No);
}

TEST(DoubleAgenda, NoNamesMatchNothingAndNoSourceStaysUnknown)
{
    const ValidSelector sel = ValidSelector::parse("Card.NamedCard");
    CardFacts none = facts("Made Up Two");
    none.mutableCold().sourceChosenName.clear();
    none.mutableCold().sourceChosenNames.clear();
    EXPECT_EQ(sel.matches(none), Match::No);
    CardFacts noSource = facts("Made Up Two");
    noSource.sourceChosenKnown = false;
    EXPECT_EQ(sel.matches(noSource), Match::Unknown);
}

TEST(DoubleAgenda, TheKeywordRowIsPartly)
{
    int seen = 0;
    for (const KeywordAutomation &row : keywordAutomationTable()) {
        if (row.family == QLatin1String("Double agenda")) {
            EXPECT_EQ(row.kind, KeywordKind::Partly);
            ++seen;
        }
    }
    EXPECT_EQ(seen, 1);
}
