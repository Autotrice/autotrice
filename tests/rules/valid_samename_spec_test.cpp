// ValidSelector: sameName predicate (supported) and NamedCard (stays manual; the refusal is the existing
// unsupported-selector gap). Scripts are made-up cards.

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

TEST(ValidSamenameSpecTest, SameNameIsSupported)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.sameName+Other"));
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.!sameName"));
}

TEST(ValidSamenameSpecTest, SameNameMatchesTheSourceName)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.nameKnown = true;
    f.name = "Twin";
    f.mutableBoardContext().sourceNameRef.known = true;
    f.mutableBoardContext().sourceNameRef.names = {"Twin"};
    const ValidSelector s = ValidSelector::parse("Creature.sameName");
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.name = "Other";
    EXPECT_EQ(s.matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("Creature.!sameName").matches(f), Match::Yes);
}

TEST(ValidSamenameSpecTest, NamedCardStaysManual)
{
    // Card.NamedCard is a readable selector.
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Card.NamedCard"));
}
