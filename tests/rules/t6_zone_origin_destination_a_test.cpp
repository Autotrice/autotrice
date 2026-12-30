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

TEST(T6ZoneOriginDestinationA, NoOriginDefinedMoveStaysManual)
{
    // The server's no-origin Defined$ path only plans a card it finds in a graveyard (or an offered trigger's event
    // card), so a Defined$ card that may be elsewhere stays manual. Underdark Rift's target is a battlefield
    // permanent, which the move loop refuses.
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Hand"));
    EXPECT_FALSE(supportedChain("ChangeZone | Defined$ Targeted | Destination$ Library | LibraryPosition$ -1"));
    EXPECT_TRUE(chainReasonsOf("ChangeZone | Defined$ Targeted | Destination$ Hand")
                    .contains(QStringLiteral("zone:ChangeZone.Origin.(none)")));
    // A TriggeredCard return with GainControl$ keeps that reason: the server does not take control of the card it
    // finds from wherever the trigger left it (t5_etb_modifiers_a_test NoOriginIsReadForTheTriggeredNewReturn).
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Destination$ Battlefield | GainControl$ True"));
    EXPECT_TRUE(
        reasonsOf("DB$ ChangeZone | Defined$ TriggeredCardLKICopy | Destination$ Battlefield | GainControl$ True")
            .contains(QStringLiteral("param:ChangeZone.GainControl")));
}

TEST(T6ZoneOriginDestinationA, NoDefinedCardAndNoOriginStaysManual)
{
    // A move with neither a target nor a Defined$ card still has no origin to read.
    EXPECT_FALSE(supported("DB$ ChangeZone | Destination$ Hand"));
    EXPECT_TRUE(
        reasonsOf("DB$ ChangeZone | Destination$ Hand").contains(QStringLiteral("zone:ChangeZone.Origin.(none)")));
}

TEST(T6ZoneOriginDestinationA, MultiZoneOriginsAreReadOnlyInTheListedForms)
{
    // `Origin$ Graveyard,Exile` picks: the server only reads a type that is entirely IsRemembered or IsImprinted, and
    // moves to a destination other than exile.
    EXPECT_TRUE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Card.IsRemembered"));
    EXPECT_TRUE(supported(
        "DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Land.YouOwn+IsImprinted"));
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Exile | ChangeType$ Card.IsRemembered"));
    // A remembered card is returned from whichever of the two zones holds it, with its counters, since #4170.
    EXPECT_TRUE(supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Battlefield | Defined$ Remembered | "
                          "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    // Another pair of zones is not looked through.
    EXPECT_FALSE(supported("DB$ ChangeZone | Origin$ Graveyard,Hand | Destination$ Battlefield | Defined$ Remembered | "
                           "WithCountersType$ P1P1 | WithCountersAmount$ 3"));
    // Named cards out of two zones and the hand choice across two zones are not resolved either.
    EXPECT_FALSE(
        supported("DB$ ChangeZone | Origin$ Graveyard,Exile | Destination$ Hand | Defined$ TriggeredNewCardLKICopy"));
    EXPECT_FALSE(supported("DB$ ChangeZone | Origin$ Hand,Graveyard | Destination$ Exile | Defined$ Targeted"));
}

TEST(T6ZoneOriginDestinationA, ChangeZoneAllMultiOriginNeedsUseAllOriginZones)
{
    // Archival Whorl / Midnight Clock: shuffle your hand and graveyard into your library. The server moves every
    // listed origin: a plain distinct hand/graveyard list shuffled into the library is the same move as the explicit
    // form.
    EXPECT_TRUE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Library | ChangeType$ Card.YouOwn | "
                  "Shuffle$ True"));
    EXPECT_TRUE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Hand | Destination$ Library | ChangeType$ Card.YouOwn | "
                  "Shuffle$ True | UseAllOriginZones$ True"));
    // Two origin zones moved one after the other (t8-216): resolved as one move per origin.
    EXPECT_TRUE(
        supported("SP$ ChangeZoneAll | Origin$ Graveyard,Exile | Destination$ Hand | ChangeType$ Elf.IsRemembered"));
    // A single origin keeps working.
    EXPECT_TRUE(supported("SP$ ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature"));
}
