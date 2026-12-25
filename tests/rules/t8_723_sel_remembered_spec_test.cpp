// t8-723: selector words the Remembered/Targeted leftovers need: TopGraveyard<N> and EquippedByTargeted.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts graveCard(int depth)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Artifact"};
    f.zoneName = "grave";
    f.graveyardDepth = depth;
    f.youControl = true;
    return f;
}
} // namespace

TEST(T8SelRemembered, TopGraveyardDepthIsSupported)
{
    EXPECT_TRUE(ValidSelector::parse("Card.TopGraveyard2+YouCtrl").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Card.TopGraveyard3").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.TopGraveyard0").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Card.TopGraveyardX").isSupported());
}

TEST(T8SelRemembered, TopGraveyardDepthMatches)
{
    const ValidSelector s = ValidSelector::parse("Card.TopGraveyard2");
    EXPECT_EQ(s.matches(graveCard(0)), Match::Yes);
    EXPECT_EQ(s.matches(graveCard(1)), Match::Yes);
    EXPECT_EQ(s.matches(graveCard(2)), Match::No);
    EXPECT_EQ(s.matches(graveCard(-1)), Match::Unknown);
    CardFacts hand = graveCard(0);
    hand.zoneName = "hand";
    EXPECT_EQ(s.matches(hand), Match::No);
}

TEST(T8SelRemembered, EquippedByTargetedMatches)
{
    const ValidSelector s = ValidSelector::parse("Creature.EquippedByTargeted");
    ASSERT_TRUE(s.isSupported());
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.equippedByTargetedKnown = true;
    EXPECT_EQ(s.matches(f), Match::No);
    f.equippedByTargeted = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
}

TEST(T8SelRemembered, PumpAllLinksAreSupported)
{
    for (const char *line :
         {"DB$ PumpAll | ValidCards$ Card.TopGraveyard2+YouCtrl | PumpZone$ Graveyard | RememberPumped$ True",
          "DB$ PumpAll | ValidCards$ Creature.EquippedByTargeted | RememberPumped$ True"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr).isEmpty())
            << line;
    }
}
