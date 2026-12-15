#include <gtest/gtest.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creatureFacts(bool targetKnown, bool targetControls)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.targetPlayerKnown = targetKnown;
    f.controlledByTarget = targetControls;
    return f;
}
} // namespace

TEST(ValidSelectorControlledBy, TargetedPlayerForms)
{
    for (const char *text : {"Creature.ControlledBy Targeted", "Creature.ControlledBy TargetedPlayer"}) {
        const ValidSelector s = ValidSelector::parse(QString::fromLatin1(text));
        ASSERT_TRUE(s.isSupported()) << text;
        EXPECT_EQ(s.matches(creatureFacts(true, true)), Match::Yes);
        EXPECT_EQ(s.matches(creatureFacts(true, false)), Match::No);
        EXPECT_EQ(s.matches(creatureFacts(false, false)), Match::Unknown);
    }
}
