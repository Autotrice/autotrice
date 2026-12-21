// T6-ZONE-ORIGIN-DESTINATION-A: ChangeZone/ChangeZoneAll origin combos (Exile, Graveyard, (none), multi-zone).
// Scripts are made-up cards; the support check (checkSupport) is what the coverage report ranks.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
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

/// A link that names an earlier target: the target-only link comes first, the ChangeZone link reads it with
/// `Defined$ Targeted` (as Underdark Rift does).
FaceSupport chainSupportOf(const char *body, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n"
                                        "A:SP$ TargetOnly | ValidTgts$ Permanent | SubAbility$ DBChange\n"
                                        "SVar:DBChange:DB$ ") +
                         QString::fromLatin1(body) + QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supportedChain(const char *body, const char *extra = "")
{
    const FaceSupport s = chainSupportOf(body, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList chainReasonsOf(const char *body, const char *extra = "")
{
    const FaceSupport s = chainSupportOf(body, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(T6ZoneOriginDestinationA, CommandZonePickReturnsACommander)
{
    // Derevi, Empyrial Tactician: "{1}{G}{W}{U}: Put NICKNAME onto the battlefield from the command zone."
    // The caster picks one of their commanders (the server's commandPick); no ChangeType$ is needed.
    EXPECT_TRUE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Battlefield"));
    EXPECT_TRUE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Battlefield | ActivationZone$ Command"));
    EXPECT_TRUE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Hand"));
}

TEST(T6ZoneOriginDestinationA, CommandZonePickShapesThatStayManual)
{
    // The command pick moves a commander to the battlefield or the hand only.
    EXPECT_FALSE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Exile"));
    EXPECT_FALSE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Library"));
    // Hidden$ False would name the picked card to the table; the server reads only a hidden pick.
    EXPECT_FALSE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Battlefield | Hidden$ False"));
    // Nothing there is taken by the caster under another player's control, shuffled or ordered.
    EXPECT_FALSE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Battlefield | GainControl$ True"));
    EXPECT_FALSE(supported("AB$ ChangeZone | Origin$ Command | Destination$ Battlefield | Shuffle$ True"));
    // An exile pick still works beside it.
    EXPECT_TRUE(supported("AB$ ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Creature"));
}

TEST(T6ZoneOriginDestinationA, DefinedCardMovesFromWhereverItIs)
{
    // Underdark Rift's roll-dice link: the target permanent goes into its owner's library. With no Origin$, the
    // card is wherever the earlier link left it, and the server finds it from the Defined$ value.
    EXPECT_TRUE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Hand"));
    EXPECT_TRUE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library"));
    EXPECT_TRUE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ -1"));
    // A position above the bottom is only resolved for a move off the battlefield, so X stays manual: it may be any
    // card down.
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ X"));
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ 2"));
    EXPECT_TRUE(chainReasonsOf("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ 2")
                    .contains(QStringLiteral("param:ChangeZone.LibraryPosition")));
    // A Count$ position could be above the bottom too, so it is refused as well.
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ N",
                                "SVar:N:Count$Valid Land.YouCtrl\n"));
    EXPECT_TRUE(chainReasonsOf("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ N",
                               "SVar:N:Count$Valid Land.YouCtrl\n")
                    .contains(QStringLiteral("param:ChangeZone.LibraryPosition")));
    // Entering-state parameters the server does not read on this path stay manual.
    EXPECT_FALSE(supportedChain(
        "ChangeZone | Defined$ Targeted | Destination$ Battlefield | WithCountersType$ P1P1 | WithCountersAmount$ 2"));
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Battlefield | FaceDown$ True"));
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | Shuffle$ True"));
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Ante"));
}

TEST(T6ZoneOriginDestinationA, NoDefinedCardAndNoOriginStaysManual)
{
    // A move with neither a target nor a Defined$ card still has no origin to read.
    EXPECT_FALSE(supported("DB$ ChangeZone | Destination$ Hand"));
    EXPECT_TRUE(
        reasonsOf("DB$ ChangeZone | Destination$ Hand").contains(QStringLiteral("zone:ChangeZone.Origin.(none)")));
}

TEST(T6ZoneOriginDestinationA, MultiZoneOriginsStayManual)
{
    // `Origin$ Graveyard,Exile` picks: the server only reads a type that is entirely IsRemembered, and moves to a
    // destination other than exile.
    EXPECT_TRUE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Card.IsRemembered"));
    EXPECT_FALSE(supported(
        "DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Land.YouOwn+IsImprinted"));
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Exile | ChangeType$ Card.IsRemembered"));
    // A Defined$ card across two zones is only moved when the first zone holds it (the resolver looks in one zone).
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Battlefield | Defined$ Remembered | "
                  "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    // Named cards out of two zones and the hand choice across two zones are not resolved either.
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | Defined$ TriggeredNewCardLKICopy"));
    EXPECT_FALSE(supported("DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | Defined$ Targeted"));
}

TEST(T6ZoneOriginDestinationA, ChangeZoneAllMultiOriginNeedsUseAllOriginZones)
{
    // Archival Whorl / Midnight Clock: shuffle your hand and graveyard into your library. The server moves every
    // listed origin only when the script says so explicitly.
    EXPECT_FALSE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Library | ChangeType$ Card.YouOwn | "
                  "Shuffle$ True"));
    EXPECT_TRUE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Library | ChangeType$ Card.YouOwn | "
                  "Shuffle$ True | UseAllOriginZones$ True"));
    // The remembered cards from among a mill, from two zones, are not resolved either.
    EXPECT_FALSE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Elf.IsRemembered"));
    // A single origin keeps working.
    EXPECT_TRUE(supported("SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature"));
}
