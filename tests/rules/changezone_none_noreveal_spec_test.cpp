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
    EXPECT_FALSE(supported("ChangeZone | Origin$ Exile | Destination$ Graveyard | ChangeType$ Creature"));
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

TEST(ChangezoneNoneNorevealSpecTest, CommandZonePickOtherShapesStayManual)
{
    // A pick needs ChangeType$; other destinations, a target and ForgetChanged$ are not read.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Command | Destination$ Hand"));
    EXPECT_FALSE(supported("ChangeZone | Origin$ Command | Destination$ Graveyard | ChangeType$ Card"));
    EXPECT_FALSE(
        supported("ChangeZone | Origin$ Command | Destination$ Hand | ChangeType$ Card | ForgetChanged$ True"));
    EXPECT_FALSE(supported("ChangeZone | ValidTgts$ Player | Origin$ Command | Destination$ Hand | ChangeType$ Card"));
}
