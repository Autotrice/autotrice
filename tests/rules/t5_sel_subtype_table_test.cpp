// T5A-SEL-SUBTYPE-TABLE: one shared subtype table for every Forge type filter. The long tail names
// subtypes the closed list missed (`Permanent.Servo`, `Creature.nonOoze`, `Creature.Time Lord`), and a
// `non`/`!` form is only a test of the same word. A changeling is every creature type and none of the
// non-creature ones, so the table has to say which is which.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts withTypes(const QStringList &types)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = types;
    f.tokenKnown = true;
    return f;
}

CardFacts changeling()
{
    CardFacts f = withTypes({"Creature"});
    f.changeling = true;
    return f;
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}

bool supported(const QString &selector)
{
    return ValidSelector::parse(selector).isSupported();
}
} // namespace

// The long-tail words the coverage report names as blockers, with their non- and ! forms.
TEST(T5SelSubtypeTable, LongTailSubtypeWordsAreRead)
{
    for (const char *word :
         {"Shark",     "Servo", "Blinkmoth", "Assembly-Worker", "Doctor", "Time Lord", "Sphere", "Locus",
          "Trap",      "Curse", "Ooze",      "Thopter",         "Horse",  "Toy",       "Archon", "Army",
          "Brushwagg", "Imp",   "Lesson",    "Quintorius",      "Kree"}) {
        EXPECT_TRUE(supported(QStringLiteral("Creature.") + word)) << word;
        EXPECT_TRUE(supported(QStringLiteral("Creature.non") + word)) << word;
        EXPECT_TRUE(supported(QStringLiteral("Creature.!") + word)) << word;
    }
}

TEST(T5SelSubtypeTable, SubtypeMatchesItsTypeLineWord)
{
    EXPECT_EQ(test("Creature.Servo", withTypes({"Artifact", "Creature", "Servo"})), Match::Yes);
    EXPECT_EQ(test("Creature.Servo", withTypes({"Creature", "Human"})), Match::No);
    EXPECT_EQ(test("Creature.nonServo", withTypes({"Creature", "Human"})), Match::Yes);
    EXPECT_EQ(test("Creature.nonServo", withTypes({"Creature", "Servo"})), Match::No);
    EXPECT_EQ(test("Land.Locus", withTypes({"Land", "Locus"})), Match::Yes);
    EXPECT_EQ(test("Land.nonLocus", withTypes({"Land", "Locus"})), Match::No);
}

// "Time Lord" is two words on the type line; the selector keeps it as one subtype.
TEST(T5SelSubtypeTable, MultiWordSubtypeReadsTheTypeLineRun)
{
    const CardFacts doctor = withTypes({"Legendary", "Creature", "Time", "Lord", "Doctor"});
    EXPECT_EQ(test("Creature.Time Lord", doctor), Match::Yes);
    EXPECT_EQ(test("Creature.Doctor", doctor), Match::Yes);
    EXPECT_EQ(test("Creature.nonTime Lord", doctor), Match::No);
    EXPECT_EQ(test("Creature.!Time Lord", doctor), Match::No);
    EXPECT_EQ(test("Creature.Time Lord", withTypes({"Creature", "Human"})), Match::No);
    // The single words are not subtypes of their own.
    EXPECT_FALSE(supported("Creature.Time"));
    EXPECT_FALSE(supported("Creature.Lord"));
}

TEST(T5SelSubtypeTable, ChangelingIsEveryCreatureTypeAndNoOther)
{
    const CardFacts c = changeling();
    for (const char *word :
         {"Servo", "Blinkmoth", "Thopter", "Doctor", "Time Lord", "Shark", "Ooze", "Horse", "Toy", "Assembly-Worker"}) {
        EXPECT_EQ(test(QStringLiteral("Creature.") + word, c), Match::Yes) << word;
    }
    for (const char *word : {"Locus", "Sphere", "Trap", "Lesson", "Curse", "Quintorius"}) {
        EXPECT_EQ(test(QStringLiteral("Card.") + word, c), Match::No) << word;
    }
}

TEST(T5SelSubtypeTable, PlaneswalkerSubtypeIsNotACreatureType)
{
    const CardFacts quintorius = withTypes({"Legendary", "Planeswalker", "Quintorius"});
    EXPECT_EQ(test("Permanent.Quintorius", quintorius), Match::Yes);
    EXPECT_EQ(test("Permanent.nonQuintorius", quintorius), Match::No);
}

TEST(T5SelSubtypeTable, UnknownTypesStayUnknown)
{
    const CardFacts unknown;
    EXPECT_EQ(test("Creature.Shark", unknown), Match::Unknown);
    EXPECT_EQ(test("Creature.nonShark", unknown), Match::Unknown);
}

TEST(T5SelSubtypeTable, InventedWordStaysUnsupported)
{
    EXPECT_FALSE(supported("Creature.Blorptastic"));
    EXPECT_FALSE(supported("Creature.nonBlorptastic"));
}
