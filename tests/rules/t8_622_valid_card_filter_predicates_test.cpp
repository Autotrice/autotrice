// t8-622: valid-card filter predicates. `dealtDamageToYouThisTurn` reads the damage record's recipients against
// the resolving player (Retaliate's "creatures that dealt damage to you this turn").

#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(bool known, QList<int> hit, int sourceController = 0)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.sourceControllerId = sourceController;
    f.dealtDamageToPlayersKnown = known;
    f.dealtDamageToPlayers = hit;
    return f;
}
} // namespace

TEST(T8_622Filters, DealtDamageToYouIsSupported)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.dealtDamageToYouThisTurn"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
}

TEST(T8_622Filters, DealtDamageToYouReadsTheRecipients)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.dealtDamageToYouThisTurn"));
    EXPECT_EQ(sel.matches(creature(true, {0, 1})), Match::Yes);
    // Damage that only hit another player is not damage to you.
    EXPECT_EQ(sel.matches(creature(true, {1})), Match::No);
    EXPECT_EQ(sel.matches(creature(true, {})), Match::No);
    // A history that is not kept answers nothing.
    EXPECT_EQ(sel.matches(creature(false, {})), Match::Unknown);
    // Without a resolving player there is no "you".
    EXPECT_EQ(sel.matches(creature(true, {0}, -1)), Match::Unknown);
}

TEST(T8_622Filters, DealtDamageToYouUsesTheCardsControllerWhenYouControlIt)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.YouCtrl+dealtDamageToYouThisTurn"));
    CardFacts f = creature(true, {2}, 0);
    f.youControl = true;
    f.controllerId = 2;
    EXPECT_EQ(sel.matches(f), Match::Yes);
}
