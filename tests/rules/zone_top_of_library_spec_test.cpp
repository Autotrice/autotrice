// ZO1: library cards named by Defined$ TopOfLibrary (23 cards): ZO1: library cards named by Defined$ TopOfLibrary (23
// cards) Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

/// The move as the second link of a chain whose first link remembers a milled card.
bool gated(const char *move)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ Mill | Defined$ You | NumCards$ 1 | RememberMilled$ True | "
                                        "SubAbility$ DBMove\nSVar:DBMove:DB$ ") +
                         QString::fromLatin1(move) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ZoneTopOfLibrarySpec, TopOfLibraryToHandGatedByRemembered)
{
    EXPECT_TRUE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand"));
    EXPECT_TRUE(gated("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
                      "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ EQ0"));
    // A Remembered gate with no earlier link that remembers anything is still refused.
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
                           "ConditionDefined$ Remembered | ConditionPresent$ Card | ConditionCompare$ EQ0"));
}

TEST(ZoneTopOfLibrarySpec, TopOfLibraryToGraveyardOptional)
{
    EXPECT_TRUE(gated("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Graveyard | "
                      "Optional$ True | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                      "ConditionCompare$ EQ0"));
    EXPECT_TRUE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Graveyard | "
                          "Optional$ True"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Graveyard | "
                           "Optional$ False"));
}

TEST(ZoneTopOfLibrarySpec, TopOfLibraryBackToTheBottom)
{
    EXPECT_TRUE(gated("ChangeZone | Optional$ True | Defined$ TopOfLibrary | Origin$ Library | "
                      "Destination$ Library | LibraryPosition$ -1 | ConditionDefined$ Remembered | "
                      "ConditionPresent$ Card | ConditionCompare$ EQ0"));
    // Position 0 would put the top card back on top, and a position on another destination means nothing.
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Library | "
                           "LibraryPosition$ 0"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Library"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
                           "LibraryPosition$ -1"));
}

TEST(ZoneTopOfLibrarySpec, TopOfLibraryToExileFaceUpAndDown)
{
    EXPECT_TRUE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile"));
    EXPECT_TRUE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
                          "ExileFaceDown$ True"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Hand | "
                           "ExileFaceDown$ True"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
                           "ExileFaceDown$ False"));
}

TEST(ZoneTopOfLibrarySpec, AnteAndOtherShapesStayManual)
{
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Ante"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Battlefield"));
    // A top card of a non-library origin, and every other API, keep refusing the form.
    EXPECT_FALSE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Graveyard | Destination$ Hand"));
    EXPECT_FALSE(supported("Destroy | Defined$ TopOfLibrary"));
    EXPECT_FALSE(supported("Pump | Defined$ TopOfLibrary | NumAtt$ 1"));
}
