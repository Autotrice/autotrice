// faceDown selector predicate: `Creature.faceDown+YouCtrl` in trigger ValidCard / ValidSource.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature(bool known, bool faceDown, bool youCtrl = true)
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    f.youControl = youCtrl;
    f.faceDownKnown = known;
    f.faceDown = faceDown;
    return f;
}

/// True when the trigger line (made-up card) is supported with no trigger-valid refusal.
bool triggerSupported(const char *trigger)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + QString::fromLatin1(trigger) +
                         QStringLiteral("\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        if (a.source.startsWith("T:")) {
            return a.supported;
        }
    }
    return false;
}
} // namespace

TEST(FacedownSelectorSpec, SelectorIsSupported)
{
    EXPECT_TRUE(ValidSelector::parse("Creature.faceDown+YouCtrl").isSupported());
    EXPECT_TRUE(ValidSelector::parse("Creature.!faceDown").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.faceDownish").isSupported());
}

TEST(FacedownSelectorSpec, Matches)
{
    const ValidSelector s = ValidSelector::parse("Creature.faceDown+YouCtrl");
    EXPECT_EQ(s.matches(creature(true, true)), Match::Yes);
    EXPECT_EQ(s.matches(creature(true, false)), Match::No);
    EXPECT_EQ(s.matches(creature(true, true, false)), Match::No);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}

TEST(FacedownSelectorSpec, Negated)
{
    const ValidSelector s = ValidSelector::parse("Creature.!faceDown");
    EXPECT_EQ(s.matches(creature(true, true)), Match::No);
    EXPECT_EQ(s.matches(creature(true, false)), Match::Yes);
    EXPECT_EQ(s.matches(creature(false, false)), Match::Unknown);
}

TEST(FacedownSelectorSpec, ChangesZoneTriggerSupported)
{
    EXPECT_TRUE(triggerSupported("T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                 "ValidCard$ Creature.faceDown+YouCtrl | TriggerZones$ Battlefield | "
                                 "Execute$ TrigDraw"));
}

TEST(FacedownSelectorSpec, DamageDoneOnceTriggerSupported)
{
    EXPECT_TRUE(
        triggerSupported("T:Mode$ DamageDoneOnce | CombatDamage$ True | ValidSource$ Creature.faceDown+YouCtrl | "
                         "ValidTarget$ Player | TriggerZones$ Battlefield | Execute$ TrigDraw"));
}

TEST(FacedownSelectorSpec, UnsupportedPropertyStaysRefused)
{
    EXPECT_FALSE(triggerSupported("T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                  "ValidCard$ Creature.faceDownish+YouCtrl | TriggerZones$ Battlefield | "
                                  "Execute$ TrigDraw"));
}
