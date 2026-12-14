// Dig/LibraryLook: optional-confirm, destination, player, and library-position forms: Dig/LibraryLook:
// optional-confirm, destination, player, and library-position forms Scripts are made-up cards.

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
} // namespace

TEST(DigOptionalDestSpecTest, DigLibraryPositionAcceptsAFixedPlaceDown)
{
    EXPECT_TRUE(supported("Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Library | LibraryPosition$ 2 | "
                          "DestinationZone2$ Graveyard"));
    EXPECT_TRUE(supported("Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone2$ Library | LibraryPosition2$ 3"));
    EXPECT_TRUE(supported("Dig | DigNum$ 3 | ChangeNum$ 1 | DestinationZone2$ Library | LibraryPosition2$ 0"));
    EXPECT_TRUE(supported("DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | LibraryPosition$ 2"));
}

TEST(DigOptionalDestSpecTest, DigLibraryPositionStaysManualBeyondTheCapOrWhenNotANumber)
{
    for (const char *bad : {"LibraryPosition$ 21", "LibraryPosition$ X", "LibraryPosition$ -2", "LibraryPosition2$ 99",
                            "LibraryPosition2$ Two"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | "
                                            "ChangeNum$ 1 | ") +
                             QString::fromLatin1(bad) + QLatin1Char('\n');
        const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
        ASSERT_EQ(s.abilities.size(), 1) << bad;
        EXPECT_FALSE(s.abilities[0].supported) << bad;
    }
}

TEST(DigOptionalDestSpecTest, DigMultipleOptionalStaysManual)
{
    // The resolver's generic yes/no would drop the rest on a "no"; only a plain Dig may skip it.
    EXPECT_FALSE(supported("DigMultiple | DigNum$ 4 | ChangeValid$ Creature,Land | Optional$ True"));
}
