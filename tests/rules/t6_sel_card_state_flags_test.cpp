// t6-sel-card-state-flags (second pass): bare state/keyword properties and land-type
// properties in Valid$ selectors. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    f.keywordsKnown = true;
    return f;
}
} // namespace

// A selector written without a base is a property of the card itself: Forge writes
// `ValidCards$ Card.IsRemembered+withoutSuspend` and `Valid$ withoutSuspend` alike.
TEST(T6SelCardStateFlags, BareKeywordPropertiesParse)
{
    for (const char *form : {"withoutSuspend", "withTypeCycling", "withStart your engines"}) {
        const ValidSelector s = ValidSelector::parse(form);
        EXPECT_TRUE(s.isSupported()) << form << " unsupported: " << s.unsupported.join(',').toStdString();
    }
}

TEST(T6SelCardStateFlags, BareKeywordPropertiesMatch)
{
    CardFacts f = creature();
    f.keywords = {QStringLiteral("Suspend:2")};
    EXPECT_EQ(ValidSelector::parse("withoutSuspend").matches(f), Match::No);
    EXPECT_EQ(ValidSelector::parse("withTypeCycling").matches(f), Match::No);
    f.keywords = {QStringLiteral("TypeCycling:Basic:2")};
    EXPECT_EQ(ValidSelector::parse("withTypeCycling").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("withoutSuspend").matches(f), Match::Yes);
    f.keywords = {QStringLiteral("Start your engines")};
    EXPECT_EQ(ValidSelector::parse("withStart your engines").matches(f), Match::Yes);
    f.keywordsKnown = false;
    EXPECT_EQ(ValidSelector::parse("withoutSuspend").matches(f), Match::Unknown);
}

// A bare type word is still a base, not a keyword test.
TEST(T6SelCardStateFlags, ABareTypeWordStaysABase)
{
    const CardFacts f = creature();
    EXPECT_EQ(ValidSelector::parse("Creature").matches(f), Match::Yes);
    EXPECT_EQ(ValidSelector::parse("Artifact").matches(f), Match::No);
    EXPECT_TRUE(ValidSelector::parse("Creature").keywordsRead().isEmpty());
}

// A granted keyword may be a whole rules sentence (Musician), and `without<sentence>` tests for exactly that one.
TEST(T6SelCardStateFlags, ASentenceKeywordIsRead)
{
    const QString sentence = QStringLiteral("At the beginning of your upkeep, sacrifice this creature");
    const ValidSelector without = ValidSelector::parse(QStringLiteral("without") + sentence);
    ASSERT_TRUE(without.isSupported()) << without.unsupported.join(',').toStdString();
    CardFacts f = creature();
    EXPECT_EQ(without.matches(f), Match::Yes);
    f.keywords = {sentence};
    EXPECT_EQ(without.matches(f), Match::No);
    // Another alternative after the sentence can't be told apart from its own commas, so that stays unsupported.
    EXPECT_FALSE(
        ValidSelector::parse(QStringLiteral("without") + sentence + QStringLiteral(",Creature")).isSupported());
}

TEST(T6SelCardStateFlags, HasANonBasicLandType)
{
    const ValidSelector s = ValidSelector::parse("Land.hasANonBasicLandType");
    ASSERT_TRUE(s.isSupported()) << s.unsupported.join(',').toStdString();

    CardFacts gate;
    gate.typesKnown = true;
    gate.types = {QStringLiteral("Land"), QStringLiteral("Gate")};
    EXPECT_EQ(s.matches(gate), Match::Yes);

    CardFacts forest;
    forest.typesKnown = true;
    forest.types = {QStringLiteral("Land"), QStringLiteral("Forest")};
    EXPECT_EQ(s.matches(forest), Match::No);

    CardFacts creatureFacts = creature();
    creatureFacts.types.append(QStringLiteral("Human"));
    EXPECT_EQ(s.matches(creatureFacts), Match::No);

    // The property is about the land type, not the card type: a Desert creature has one.
    CardFacts desert;
    desert.typesKnown = true;
    desert.types = {QStringLiteral("Creature"), QStringLiteral("Desert")};
    EXPECT_EQ(ValidSelector::parse("Card.hasANonBasicLandType").matches(desert), Match::Yes);

    CardFacts unknown; // no script: the type line is unreadable
    EXPECT_EQ(s.matches(unknown), Match::Unknown);
}

// A battlefield static may have changed the type line (typesMutable): like every other type test
// (hasType), the land-type properties then answer Unknown instead of trusting the printed words.
TEST(T6SelCardStateFlags, HasANonBasicLandTypeHonoursMutableTypes)
{
    const ValidSelector card = ValidSelector::parse("Card.hasANonBasicLandType");
    const ValidSelector land = ValidSelector::parse("Land.hasANonBasicLandType");
    CardFacts gate;
    gate.typesKnown = true;
    gate.types = {QStringLiteral("Land"), QStringLiteral("Gate")};
    EXPECT_EQ(card.matches(gate), Match::Yes);
    gate.typesMutable = true; // the static may have removed Gate
    EXPECT_EQ(card.matches(gate), Match::Unknown);
    EXPECT_EQ(land.matches(gate), Match::Unknown);

    CardFacts forest;
    forest.typesKnown = true;
    forest.types = {QStringLiteral("Land"), QStringLiteral("Forest")};
    EXPECT_EQ(card.matches(forest), Match::No);
    forest.typesMutable = true; // the static may have added a nonbasic land type
    EXPECT_EQ(card.matches(forest), Match::Unknown);
}
