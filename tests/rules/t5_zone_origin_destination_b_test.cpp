// T5A-ZONE-ORIGIN-DESTINATION-B: ChangeZone(All) destination combos and Counter destinations. Scripts are made-up
// cards; the support check (checkSupport) is what the coverage report ranks.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const FaceSupport s = supportOf(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(T5ZoneOriginDestinationB, CounterToTopOrBottomOfLibraryIsSupported)
{
    // Memory Lapse / Lapse of Certainty / Ulgrotha Charm put the countered spell on top of its owner's library;
    // Spell Crumple puts it on the bottom. TopOfLibrary / BottomOfLibrary are the library without a LibraryPosition$.
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ TopOfLibrary"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ BottomOfLibrary"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Library"));
    EXPECT_TRUE(
        supported("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Library | LibraryPosition$ -1"));
}

TEST(T5ZoneOriginDestinationB, HandPickToGraveyardIsSupported)
{
    // Song of Seasons puts one of the sought cards from your hand into your graveyard.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Hand | Destination$ Graveyard | ChangeType$ Land.IsRemembered | "
                          "ChangeNum$ 1 | Mandatory$ True | SelectPrompt$ Select a card to put onto the graveyard"));
}

TEST(T5ZoneOriginDestinationB, CounterToBattlefieldStaysManual)
{
    // Desertion puts the countered artifact or creature onto the battlefield. That needs the countered spell to enter
    // as a permanent (ETB replacements and triggers), not just a destination word, so it stays manual.
    EXPECT_FALSE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Battlefield"));
    EXPECT_TRUE(reasonsOf("Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Battlefield")
                    .contains(QStringLiteral("zone:Counter.Destination.Battlefield")));
}

TEST(T5ZoneOriginDestinationB, ChangeZoneAllToCommandZoneIsSupported)
{
    // Leadership Vacuum: each commander the targeted player controls goes from the battlefield to the command zone.
    EXPECT_TRUE(supported("ChangeZoneAll | ValidTgts$ Player | Origin$ Battlefield | Destination$ Command | "
                          "ChangeType$ Permanent.IsCommander+TargetedPlayerCtrl"));
}

TEST(T5ZoneOriginDestinationB, ChangeZoneAllOtherDestinationsStillRead)
{
    // A plain mass move keeps working beside the command-zone one.
    EXPECT_TRUE(supported("ChangeZoneAll | Origin$ Battlefield | Destination$ Exile | ChangeType$ Creature"));
    EXPECT_TRUE(supported("ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature"));
}

TEST(T5ZoneOriginDestinationB, ChangeZoneBattlefieldToCommandStaysManual)
{
    // Hellkite Courser returns the commander to the command zone; a battlefield permanent leaving for the command zone
    // is not resolved yet.
    EXPECT_FALSE(
        supported("ChangeZone | Origin$ Battlefield | Destination$ Command | Defined$ DelayTriggerRememberedLKI"));
    EXPECT_TRUE(
        reasonsOf("ChangeZone | Origin$ Battlefield | Destination$ Command | Defined$ DelayTriggerRememberedLKI")
            .contains(QStringLiteral("zone:ChangeZone.Destination.Command")));
}
