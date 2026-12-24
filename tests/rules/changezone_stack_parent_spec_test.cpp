// B4: ChangeZone Origin.Stack, Defined Parent, Origin.Command/Exile.
// Q2c: an Effect exiles itself from the command zone (its triggers live there by default), and ExileFaceDown moves
// from the hand, the library or the top of the library. Scripts are made-up cards.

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

TEST(ChangezoneStackParentSpecTest, CommandZoneExileSelfStaysManual)
{
    // The ChangeZone handler moves a card out of the command zone only onto the battlefield (or as a commander pick),
    // so a `Defined$ Self` exile from there stays manual (#2298). An Effect's end-of-life exile is read separately
    // (EffectStaticSelfExileEndsTheEffect below).
    EXPECT_FALSE(supported("ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
    EXPECT_TRUE(supported("ChangeZone | Defined$ Self | Origin$ Command | Destination$ Battlefield"));
}

namespace
{
bool effectSupported(const char *svars)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n"
                                        "A:SP$ Effect | Triggers$ T | Duration$ EOT\n") +
                         QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ChangezoneStackParentSpecTest, EffectStaticSelfExileEndsTheEffect)
{
    // An Effect's triggers are in the command zone by default, so TriggerZones$ Command may be left out.
    EXPECT_TRUE(effectSupported("SVar:T:Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Gone | Static$ True\n"
                                "SVar:Gone:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
    // The parameters may come in either order.
    EXPECT_TRUE(effectSupported("SVar:T:Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Gone | Static$ True\n"
                                "SVar:Gone:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self"));
}

TEST(ChangezoneStackParentSpecTest, EffectStaticSelfExileFromAnotherZoneStaysManual)
{
    EXPECT_FALSE(effectSupported("SVar:T:Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Gone | Static$ True | "
                                 "TriggerZones$ Graveyard\n"
                                 "SVar:Gone:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
    // An Effect's other SVar reaches the same line: the chain is read without it, as the server retires the Effect.
    EXPECT_TRUE(effectSupported("SVar:T:Mode$ Phase | Phase$ Upkeep | Execute$ Do\n"
                                "SVar:Do:DB$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ Gone\n"
                                "SVar:Gone:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile"));
}

TEST(ChangezoneStackParentSpecTest, HandPickExilesFaceDown)
{
    EXPECT_TRUE(supported(
        "ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ExileFaceDown$ True | Mandatory$ True"));
}

TEST(ChangezoneStackParentSpecTest, LibrarySearchExilesFaceDown)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
                          "ExileFaceDown$ True | Mandatory$ True"));
    // ZO1: the named top card could already be exiled face down.
    EXPECT_TRUE(supported("ChangeZone | Defined$ TopOfLibrary | Origin$ Library | Destination$ Exile | "
                          "ExileFaceDown$ True"));
}

TEST(ChangezoneStackParentSpecTest, ExileFaceDownOtherShapesStayManual)
{
    // Only a move into exile goes face down, and only True is read.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | "
                           "ExileFaceDown$ True"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand | Destination$ Exile | ChangeType$ Card | ExileFaceDown$ False"));
    // A Defined$ move out of a hand other than Self stays manual.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ Remembered | "
                           "ExileFaceDown$ True"));
}
