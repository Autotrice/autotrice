// B1: ChangeZone targets:none (untargeted picks without Hidden$), NoReveal$ on a library search, and UnlessCost$ on a
// hand pick. Scripts are made-up cards.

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

TEST(ChangezoneNoneNorevealSpecTest, UntargetedGraveyardPickWithoutHiddenIsSupported)
{
    // Forge reads an untargeted move with no Defined$ as a hidden pick even when Hidden$ is left out.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn"));
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature.YouOwn | Hidden$ True"));
}

TEST(ChangezoneNoneNorevealSpecTest, GraveyardPickWithAPlayerArrowAndNoHiddenStaysManual)
{
    // A ValidTgts$ link without Hidden$ names its card by an arrow; a player target gives no card.
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Player | Origin$ Graveyard | Destination$ Hand | "
                           "ChangeType$ Creature"));
}

TEST(ChangezoneNoneNorevealSpecTest, UntargetedBattlefieldPickWithoutHiddenIsSupported)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Battlefield | Destination$ Hand | ChangeType$ Creature.YouCtrl"));
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Player | Origin$ Battlefield | Destination$ Hand | "
                           "ChangeType$ Creature"));
}

TEST(ChangezoneNoneNorevealSpecTest, LibrarySearchNoRevealIsSupported)
{
    const char *search = "ChangeZone | Origin$ Library | Destination$ Graveyard | ChangeType$ Card | ChangeNum$ 1 | "
                         "Hidden$ True | ";
    EXPECT_FALSE(supported((QByteArray(search) + "NoReveal$ Maybe").constData()));
    EXPECT_TRUE(supported((QByteArray(search) + "NoReveal$ True").constData()));
    // It can't say so beside Reveal$ True.
    EXPECT_FALSE(supported((QByteArray(search) + "NoReveal$ True | Reveal$ True").constData()));
}

TEST(ChangezoneNoneNorevealSpecTest, HandPickWithUnlessCostIsSupported)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | Hidden$ True | "
                          "ChangeNum$ 1 | UnlessCost$ PayLife<4> | UnlessPayer$ You | UnlessSwitched$ True"));
    // A cost the server can't pay stays manual.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand | Destination$ Library | ChangeType$ Card | Hidden$ True | "
                           "UnlessCost$ Mystery<4>"));
}

TEST(ChangezoneNoneNorevealSpecTest, UntargetedExilePickNotAmongRememberedCardsIsSupported)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Creature.YouOwn"));
    EXPECT_TRUE(supported(
        "ChangeZone | Origin$ Exile | Destination$ Battlefield | ChangeType$ Land | Hidden$ True | ChangeNum$ 1"));
}

TEST(ChangezoneNoneNorevealSpecTest, ExilePickOtherShapesStayManual)
{
    // #2215 made an exile pick into the graveyard supported (Binding Negotiation); the library is still not read.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Creature"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Exile | Destination$ Library | ChangeType$ Creature"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Creature | Hidden$ False"));
    EXPECT_FALSE(
        supported("ChangeZone | ValidTgts$ Player | Origin$ Exile | Destination$ Hand | ChangeType$ Creature"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Command | Destination$ Hand | ChangeType$ Card | Hidden$ False"));
}

TEST(ChangezoneNoneNorevealSpecTest, UntargetedCommandZonePickIsSupported)
{
    EXPECT_TRUE(supported("ChangeZone | Origin$ Command | Destination$ Hand | ChangeType$ Card.YouOwn"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Command | Destination$ Battlefield | ChangeType$ Creature | Hidden$ "
                          "True | ChangeNum$ 1"));
}

// Q2b: a named card in the library moves out (Defined$ ChosenCard / Imprinted; the top card is ZO1 and the
// remembered cards RAMP-SEARCH, read before this).
TEST(ChangezoneNoneNorevealSpecTest, DefinedLibraryMoveToEveryReadDestinationIsSupported)
{
    for (const char *destination : {"Hand", "Graveyard", "Exile", "Battlefield"}) {
        EXPECT_TRUE(
            supported((QByteArray("ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ ") + destination)
                          .constData()))
            << destination;
        EXPECT_TRUE(
            supported((QByteArray("ChangeZone | Defined$ Imprinted | Origin$ Library | Destination$ ") + destination)
                          .constData()))
            << destination;
    }
    EXPECT_TRUE(supported("ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Battlefield | "
                          "Imprint$ True | Optional$ True"));
}

TEST(ChangezoneNoneNorevealSpecTest, DefinedLibraryMoveReadsHiddenAndNoReveal)
{
    const char *base = "ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Hand | ";
    EXPECT_TRUE(supported((QByteArray(base) + "Hidden$ True").constData()));
    EXPECT_TRUE(supported((QByteArray(base) + "Hidden$ False").constData()));
    EXPECT_TRUE(supported((QByteArray(base) + "NoReveal$ True").constData()));
    EXPECT_TRUE(supported((QByteArray(base) + "Reveal$ False").constData()));
    EXPECT_FALSE(supported((QByteArray(base) + "NoReveal$ Maybe").constData()));
    EXPECT_FALSE(supported((QByteArray(base) + "NoReveal$ True | Reveal$ True").constData()));
}

TEST(ChangezoneNoneNorevealSpecTest, DefinedLibraryMoveOtherShapesStayManual)
{
    // Only ChosenCard and Imprinted name a library card here.
    EXPECT_FALSE(supported("ChangeZone | Defined$ Self | Origin$ Library | Destination$ Hand"));
    // A destination the library move does not read.
    EXPECT_FALSE(supported("ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Stack"));
    EXPECT_FALSE(supported("ChangeZone | Defined$ ChosenCard | Origin$ Library | Destination$ Ante"));
}

// Q2b: one untargeted pick across two of the caster's own zones.
TEST(ChangezoneNoneNorevealSpecTest, OwnTwoZonePicksAreSupported)
{
    for (const char *origins : {"Hand,Graveyard", "Graveyard,Hand", "Library,Graveyard", "Graveyard,Library",
                                "Hand,Library", "Library,Hand"}) {
        EXPECT_TRUE(supported((QByteArray("ChangeZone | Origin$ ") + origins +
                               " | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ 1")
                                  .constData()))
            << origins;
    }
    EXPECT_TRUE(supported("ChangeZone | Origin$ Library,Graveyard | Destination$ Hand | ChangeType$ Land.Basic | "
                          "ChangeNum$ 1"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard,Library | Destination$ Library | ChangeType$ Card | "
                          "ChangeNum$ 5 | Shuffle$ False | RememberChanged$ True | Mandatory$ True"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Aura | "
                          "AttachedTo$ Self | ChangeNum$ 1"));
}

TEST(ChangezoneNoneNorevealSpecTest, OwnTwoZonePickOtherShapesStayManual)
{
    // A named player's zones follow their own path; this pick is the caster's own.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand,Graveyard | Destination$ Battlefield | ChangeType$ Creature | "
                           "DefinedPlayer$ Targeted"));
    // A pick is private: Hidden$ False would name the card to the table.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand,Library | Destination$ Hand | ChangeType$ Card | Hidden$ False"));
    // A third zone, or the sideboard (Commander has none), is not this pick.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand,Graveyard,Library | Destination$ Hand | ChangeType$ Card"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand,Sideboard | Destination$ Hand | ChangeType$ Card"));
    // A destination the pick does not read.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Hand,Graveyard | Destination$ Graveyard | ChangeType$ Card"));
}

TEST(ChangezoneNoneNorevealSpecTest, CommandZonePickOtherShapesStayManual)
{
    // #2161 made a pick with no ChangeType$ supported (every commander is a candidate, Derevi); other destinations, a
    // target and ForgetChanged$ are not read.
    EXPECT_TRUE(supported("ChangeZone | Origin$ Command | Destination$ Hand"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Command | Destination$ Library"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Command | Destination$ Graveyard | ChangeType$ Card"));
    EXPECT_FALSE(
        supported("ChangeZone | Origin$ Command | Destination$ Hand | ChangeType$ Card | ForgetChanged$ True"));
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Player | Origin$ Command | Destination$ Hand | ChangeType$ Card"));
}
