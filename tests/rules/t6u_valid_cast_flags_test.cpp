// How a spell was cast (indexed kicker, Teamwork, bargained, escaped, surged) and a Case's IsSolved
// designation, read from CardFacts. Every one of them answers Unknown until a caller records the fact.
#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts spell()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.youControl = true;
    f.isSource = true;
    return f;
}

Match matches(const char *text, const CardFacts &facts)
{
    return ValidSelector::parse(QString::fromLatin1(text)).matches(facts);
}
} // namespace

TEST(T6uValidCastFlags, Supported)
{
    for (const char *text :
         {"Card.Self+kicked 1", "Card.Self+kicked 2", "Card.Self+!kicked 1", "Card.Self+Teamwork",
          "Card.Self+!Teamwork", "Spell.Teamwork", "Card.Self+bargained", "Card.Self+!bargained", "Card.Self+escaped",
          "Card.Self+!escaped", "Card.Self+surged", "Card.Self+!surged", "Card.Self+IsSolved", "Card.Self+!IsSolved"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(text)).isSupported()) << text;
    }
}

TEST(T6uValidCastFlags, IndexedKickerReadsTheKickCount)
{
    const ValidSelector first = ValidSelector::parse(QStringLiteral("Card.Self+kicked 1"));
    const ValidSelector second = ValidSelector::parse(QStringLiteral("Card.Self+kicked 2"));
    ASSERT_TRUE(first.isSupported() && second.isSupported());

    CardFacts facts = spell();
    EXPECT_EQ(first.matches(facts), Match::Unknown); // no cast record
    EXPECT_EQ(second.matches(facts), Match::Unknown);

    facts.kickedKnown = true;
    facts.mutableCold().timesKicked = 0;
    EXPECT_EQ(first.matches(facts), Match::No);
    EXPECT_EQ(second.matches(facts), Match::No);

    facts.kicked = true;
    facts.mutableCold().timesKicked = 1;
    EXPECT_EQ(first.matches(facts), Match::Yes);
    EXPECT_EQ(second.matches(facts), Match::No);

    facts.mutableCold().timesKicked = 2;
    EXPECT_EQ(first.matches(facts), Match::Yes);
    EXPECT_EQ(second.matches(facts), Match::Yes);

    EXPECT_EQ(matches("Card.Self+!kicked 1", facts), Match::No);
    facts.kickedKnown = false;
    EXPECT_EQ(matches("Card.Self+!kicked 1", facts), Match::Unknown); // Unknown stays Unknown when negated
}

TEST(T6uValidCastFlags, Teamwork)
{
    const ValidSelector teamwork = ValidSelector::parse(QStringLiteral("Spell.Teamwork"));
    const ValidSelector notTeamwork = ValidSelector::parse(QStringLiteral("Spell.!Teamwork"));
    ASSERT_TRUE(teamwork.isSupported() && notTeamwork.isSupported());

    CardFacts facts = spell();
    facts.onStackZone = true; // Spell.Teamwork is judged on the spell while it is on the stack
    EXPECT_EQ(teamwork.matches(facts), Match::Unknown);
    EXPECT_EQ(notTeamwork.matches(facts), Match::Unknown);

    facts.teamworkKnown = true;
    EXPECT_EQ(teamwork.matches(facts), Match::No);
    EXPECT_EQ(notTeamwork.matches(facts), Match::Yes);

    facts.teamwork = true;
    EXPECT_EQ(teamwork.matches(facts), Match::Yes);
    EXPECT_EQ(notTeamwork.matches(facts), Match::No);
}

TEST(T6uValidCastFlags, Bargained)
{
    const ValidSelector bargained = ValidSelector::parse(QStringLiteral("Card.Self+bargained"));
    ASSERT_TRUE(bargained.isSupported());

    CardFacts facts = spell();
    EXPECT_EQ(bargained.matches(facts), Match::Unknown);

    facts.bargainedKnown = true;
    EXPECT_EQ(bargained.matches(facts), Match::No);
    facts.bargained = true;
    EXPECT_EQ(bargained.matches(facts), Match::Yes);
    EXPECT_EQ(matches("Card.Self+!bargained", facts), Match::No);
}

TEST(T6uValidCastFlags, Escaped)
{
    const ValidSelector escaped = ValidSelector::parse(QStringLiteral("Card.Self+escaped"));
    ASSERT_TRUE(escaped.isSupported());

    CardFacts facts = spell();
    EXPECT_EQ(escaped.matches(facts), Match::Unknown);

    facts.escapedKnown = true;
    EXPECT_EQ(escaped.matches(facts), Match::No);
    facts.escaped = true;
    EXPECT_EQ(escaped.matches(facts), Match::Yes);
    EXPECT_EQ(matches("Card.Self+!escaped", facts), Match::No);
}

TEST(T6uValidCastFlags, Surged)
{
    const ValidSelector surged = ValidSelector::parse(QStringLiteral("Card.Self+surged"));
    ASSERT_TRUE(surged.isSupported());

    CardFacts facts = spell();
    EXPECT_EQ(surged.matches(facts), Match::Unknown);

    facts.surgedKnown = true;
    EXPECT_EQ(surged.matches(facts), Match::No);
    facts.surged = true;
    EXPECT_EQ(surged.matches(facts), Match::Yes);
    EXPECT_EQ(matches("Card.Self+!surged", facts), Match::No);
}

TEST(T6uValidCastFlags, IsSolvedReadsTheCaseDesignation)
{
    const ValidSelector solved = ValidSelector::parse(QStringLiteral("Card.Self+IsSolved"));
    const ValidSelector unsolved = ValidSelector::parse(QStringLiteral("Card.Self+!IsSolved"));
    ASSERT_TRUE(solved.isSupported() && unsolved.isSupported());

    CardFacts facts = spell();
    EXPECT_EQ(solved.matches(facts), Match::Unknown);
    EXPECT_EQ(unsolved.matches(facts), Match::Unknown);

    facts.solvedKnown = true;
    EXPECT_EQ(solved.matches(facts), Match::No);
    EXPECT_EQ(unsolved.matches(facts), Match::Yes);

    facts.solved = true;
    EXPECT_EQ(solved.matches(facts), Match::Yes);
    EXPECT_EQ(unsolved.matches(facts), Match::No);
}
