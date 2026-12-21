// T6-SEL-SUBTYPE-TABLE: a subtype is a type word whatever its shape. T5A put the whole official list in
// one table, but the base-word test still only accepted a single capitalised word, so a selector that
// *started* with a hyphenated ("Assembly-Worker"), several-word ("Time Lord") or apostrophe ("Urza's")
// subtype was refused. The table decides now, not the shape.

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
    return f;
}

bool supported(const QString &selector)
{
    return ValidSelector::parse(selector).isSupported();
}

Match test(const QString &selector, const CardFacts &card)
{
    const ValidSelector s = ValidSelector::parse(selector);
    EXPECT_TRUE(s.isSupported()) << selector.toStdString();
    return s.matches(card);
}
} // namespace

// Autonomous Assembler: ValidTgts$ Assembly-Worker.YouCtrl.
TEST(T6SelSubtypeTable, HyphenatedSubtypeIsABaseWord)
{
    const CardFacts assembler = withTypes({"Artifact", "Creature", "Assembly-Worker"});
    EXPECT_TRUE(supported("Assembly-Worker"));
    EXPECT_TRUE(supported("Assembly-Worker.YouCtrl"));
    EXPECT_TRUE(supported("Assembly-Worker.nonBlinkmoth"));
    EXPECT_EQ(test("Assembly-Worker", assembler), Match::Yes);
    EXPECT_EQ(test("Assembly-Worker", withTypes({"Creature", "Human"})), Match::No);
    // The same word after a dot keeps working.
    EXPECT_EQ(test("Creature.Assembly-Worker", assembler), Match::Yes);
    EXPECT_EQ(test("Creature.nonAssembly-Worker", assembler), Match::No);
    EXPECT_EQ(test("Creature.!Assembly-Worker", assembler), Match::No);
}

// Time Lord Regeneration: ValidTgts$ Time Lord.YouCtrl and Valid$ Creature.Time Lord.
TEST(T6SelSubtypeTable, MultiWordSubtypeIsABaseWord)
{
    const CardFacts doctor = withTypes({"Legendary", "Creature", "Time", "Lord", "Doctor"});
    EXPECT_TRUE(supported("Time Lord"));
    EXPECT_TRUE(supported("Time Lord.YouCtrl"));
    EXPECT_EQ(test("Time Lord", doctor), Match::Yes);
    EXPECT_EQ(test("Time Lord", withTypes({"Creature", "Human"})), Match::No);
    EXPECT_EQ(test("Creature.Time Lord", doctor), Match::Yes);
    EXPECT_EQ(test("Creature.!Time Lord", doctor), Match::No);
    // Neither half is a Time Lord on its own.
    EXPECT_FALSE(supported("Creature.Time"));
    EXPECT_FALSE(supported("Creature.Lord"));
}

// A land subtype with an apostrophe (Urza's Tower): the punctuation is part of the word.
TEST(T6SelSubtypeTable, ApostropheSubtypeIsABaseWord)
{
    const CardFacts tower = withTypes({"Land", "Urza's", "Tower"});
    EXPECT_TRUE(supported("Urza's"));
    EXPECT_EQ(test("Urza's", tower), Match::Yes);
    EXPECT_EQ(test("Urza's", withTypes({"Land", "Forest"})), Match::No);
}

// A caller that did not read the type line never gets a firm No from a subtype base.
TEST(T6SelSubtypeTable, UnknownTypeLineStaysUnknown)
{
    const CardFacts unknown;
    EXPECT_EQ(test("Assembly-Worker", unknown), Match::Unknown);
    EXPECT_EQ(test("Time Lord", unknown), Match::Unknown);
}

// The table is a closed list: an invented word keeps its refusal as a property, hyphen or not.
TEST(T6SelSubtypeTable, InventedWordStaysUnsupported)
{
    EXPECT_FALSE(supported("Card.Blorptastic"));
    EXPECT_FALSE(supported("Card.Blorp-Tastic"));
    EXPECT_FALSE(supported("Blorp-Tastic"));
    EXPECT_FALSE(supported("Blorp Tastic"));
}
