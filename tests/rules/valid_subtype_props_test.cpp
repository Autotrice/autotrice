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
} // namespace

TEST(ValidSubtypeProps, RebelMatchesOnlyRebels)
{
    EXPECT_EQ(test("Permanent.Rebel", withTypes({"Creature", "Rebel"})), Match::Yes);
    EXPECT_EQ(test("Permanent.Rebel", withTypes({"Creature", "Human"})), Match::No);
}

TEST(ValidSubtypeProps, NonWordAndHyphen)
{
    EXPECT_EQ(test("Creature.nonGorgon", withTypes({"Creature", "Gorgon"})), Match::No);
    EXPECT_EQ(test("Creature.nonGorgon", withTypes({"Creature", "Human"})), Match::Yes);
    EXPECT_EQ(test("Creature.Assembly-Worker", withTypes({"Creature", "Assembly-Worker"})), Match::Yes);
    EXPECT_EQ(test("Creature.Assembly-Worker", withTypes({"Creature", "Human"})), Match::No);
}

TEST(ValidSubtypeProps, ChangelingIsCreatureTypesOnly)
{
    const CardFacts c = changeling();
    EXPECT_EQ(test("Creature.Rebel", c), Match::Yes);
    EXPECT_EQ(test("Creature.Mercenary", c), Match::Yes);
    for (const char *word : {"Spacecraft", "Gate", "Arcane", "Cave", "Town"}) {
        EXPECT_EQ(test(QStringLiteral("Card.") + word, c), Match::No) << word;
    }
}

TEST(ValidSubtypeProps, PermanentRejectsInstantInLibrary)
{
    CardFacts instant = withTypes({"Instant"});
    instant.offBattlefield = true;
    EXPECT_EQ(test("Card.Permanent", instant), Match::No);
    EXPECT_EQ(test("Card.nonPermanent", instant), Match::Yes);
    CardFacts creature = withTypes({"Creature"});
    creature.offBattlefield = true;
    EXPECT_EQ(test("Card.Permanent", creature), Match::Yes);
    EXPECT_EQ(test("Card.Permanent", withTypes({"Instant"})), Match::Yes); // on the battlefield
}

TEST(ValidSubtypeProps, OutlawCoversFiveTypes)
{
    for (const char *type : {"Assassin", "Mercenary", "Pirate", "Rogue", "Warlock"}) {
        CardFacts c = withTypes({"Creature", type});
        c.youControl = true;
        EXPECT_EQ(test("Creature.Outlaw+YouCtrl", c), Match::Yes) << type;
        EXPECT_EQ(test("Creature.nonOutlaw", c), Match::No) << type;
    }
    EXPECT_EQ(test("Creature.Outlaw", withTypes({"Creature", "Human"})), Match::No);
    EXPECT_EQ(test("Creature.nonOutlaw", withTypes({"Creature", "Human"})), Match::Yes);
    EXPECT_EQ(test("Creature.Outlaw", changeling()), Match::Yes);
}

TEST(ValidSubtypeProps, InventedWordStaysUnsupported)
{
    EXPECT_FALSE(ValidSelector::parse("Creature.Blorptastic").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.nonBlorptastic").isSupported());
}
