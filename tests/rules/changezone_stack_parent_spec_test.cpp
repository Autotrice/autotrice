// B4: ChangeZone Origin.Stack, Defined Parent, Origin.Command/Exile: B4: ChangeZone Origin.Stack, Defined Parent,
// Origin.Command/Exile Scripts are made-up cards.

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

namespace
{
bool parentMove(const char *link)
{
    const QString svar =
        QStringLiteral("SVar:DBBack:DB$ ChangeZone | Origin$ Stack | Defined$ Parent | ") + QString::fromLatin1(link);
    return supported("Draw | NumCards$ 1 | SubAbility$ DBBack", svar.toLatin1().constData());
}
} // namespace

TEST(ChangezoneStackParentSpecTest, SpellReturnsToHand)
{
    EXPECT_TRUE(parentMove("Destination$ Hand"));
}

TEST(ChangezoneStackParentSpecTest, SpellShufflesIntoLibrary)
{
    EXPECT_TRUE(parentMove("Destination$ Library | Shuffle$ True"));
}

TEST(ChangezoneStackParentSpecTest, SpellGoesToLibraryBottomOrTop)
{
    EXPECT_TRUE(parentMove("Destination$ Library | LibraryPosition$ -1"));
    EXPECT_TRUE(parentMove("Destination$ Library | LibraryPosition$ 0"));
}

TEST(ChangezoneStackParentSpecTest, SpellGoesToExile)
{
    EXPECT_TRUE(parentMove("Destination$ Exile"));
}

TEST(ChangezoneStackParentSpecTest, LibraryPositionDownTheLibraryStaysManual)
{
    EXPECT_FALSE(parentMove("Destination$ Library | LibraryPosition$ 6"));
}

TEST(ChangezoneStackParentSpecTest, OtherDestinationsAndParamsStayManual)
{
    EXPECT_FALSE(parentMove("Destination$ Graveyard"));
    EXPECT_FALSE(parentMove("Destination$ Battlefield"));
    EXPECT_FALSE(parentMove("Destination$ Hand | Shuffle$ True"));
    EXPECT_FALSE(parentMove("Destination$ Hand | LibraryPosition$ -1"));
    EXPECT_FALSE(parentMove("Destination$ Hand | Tapped$ True"));
    EXPECT_FALSE(parentMove("Destination$ Hand | ConditionDefined$ Remembered | ConditionPresent$ Card"));
}

TEST(ChangezoneStackParentSpecTest, ParentWithoutStackOriginStaysManual)
{
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | SubAbility$ DBBack",
                           "SVar:DBBack:DB$ ChangeZone | Origin$ Graveyard | Defined$ Parent | Destination$ Hand"));
}

TEST(ChangezoneStackParentSpecTest, CommandZoneCommanderPickStillWorks)
{
    // Command Beacon: a hidden pick of your commander from the command zone (already automated by B1).
    EXPECT_TRUE(supported("ChangeZone | ChangeType$ Card.IsCommander+YouOwn | ChangeNum$ 1 | Mandatory$ True | "
                          "Origin$ Command | Destination$ Hand | Hidden$ True"));
}

TEST(ChangezoneStackParentSpecTest, EffectObjectCommandExileStaysManual)
{
    // An Effect object leaving the command zone is not a card the server models.
    EXPECT_FALSE(supported("ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
}
