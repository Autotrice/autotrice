// t5a-duration-ateot: end-step duties (AtEOT) on Pump/ChangeZoneAll/Animate, LeaveBattlefield on Pump/Animate, and
// ReplaceDyingDefined on Pump/Fight.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T5DurationAtEot, PumpAtEot)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Exile"));
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Sacrifice"));
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ YourExile"));
    // Nothing at the end step returns a permanent to hand.
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Hand"));
    EXPECT_TRUE(reasons("Pump | ValidTgts$ Creature | NumAtt$ +1 | AtEOT$ Hand").contains("param:Pump.AtEOT"));
}

TEST(T5DurationAtEot, ChangeZoneAllAtEot)
{
    EXPECT_TRUE(
        supported("ChangeZoneAll | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn | "
                  "AtEOT$ Sacrifice"));
    EXPECT_TRUE(
        supported("ChangeZoneAll | Origin$ Graveyard | Destination$ Battlefield | ChangeType$ Creature.YouOwn | "
                  "AtEOT$ YourExileUpkeep"));
    // Only a move onto the battlefield leaves permanents for the end step.
    EXPECT_FALSE(supported("ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn | "
                           "AtEOT$ Exile"));
}

TEST(T5DurationAtEot, AnimateAtEot)
{
    // The animation's own duration does not decide the duty: the card is exiled at the end step either way.
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | AtEOT$ Exile"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | Duration$ Permanent | AtEOT$ Sacrifice"));
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | Duration$ Permanent | AtEOT$ YourExile"));
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | AtEOT$ Hand"));
    EXPECT_FALSE(supported("AnimateAll | ValidCards$ Creature | Keywords$ Haste | AtEOT$ Exile"));
}

TEST(T5DurationAtEot, PumpLeaveBattlefield)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | KW$ Haste | LeaveBattlefield$ Exile | Duration$ Permanent"));
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | KW$ Haste | LeaveBattlefield$ Hand"));
}

TEST(T5DurationAtEot, AnimateLeaveBattlefield)
{
    EXPECT_TRUE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | Duration$ Permanent | "
                          "LeaveBattlefield$ Exile"));
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | Keywords$ Haste | LeaveBattlefield$ Hand"));
}

TEST(T5DurationAtEot, PumpReplaceDyingDefined)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ -5 | NumDef$ -5 | IsCurse$ True | "
                          "ReplaceDyingDefined$ Targeted"));
    // The remembered form is the creatures the same link damaged, which a Pump never does.
    EXPECT_FALSE(supported("Pump | NumAtt$ -1 | Defined$ Remembered | ReplaceDyingDefined$ Remembered"));
}
