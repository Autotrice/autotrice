// J4b: ChangeZone Chooser$ Targeted on "target player searches their library". Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &ability)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | ") + ability + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}

const QString kBase = QStringLiteral("ValidTgts$ Player | Origin$ Library | ChangeType$ Land.Basic | ");
const QString kChooser = QStringLiteral("param:ChangeZone.Chooser");
const QString kPlayer = QStringLiteral("param:ChangeZone.DefinedPlayer");
} // namespace

TEST(ChangezoneChooserRestSpecTest, TargetedPlayerSearchesTheirOwnLibrary)
{
    EXPECT_TRUE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Tapped$ True | Chooser$ Targeted")).isEmpty());
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Hand | Chooser$ TargetedPlayer")).isEmpty());
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Library | LibraryPosition$ 0 | Mandatory$ True | "
                                               "ChangeNum$ 1 | Chooser$ Targeted"))
                    .isEmpty());
}

TEST(ChangezoneChooserRestSpecTest, CasterSearchKeepsItsNarrowShapes)
{
    // Positive control: the caster's search of the target's library into exile.
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Exile | Chooser$ You")).isEmpty());
    // The caster still can't put a found card onto the target's battlefield.
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ You")).contains(kPlayer));
}

TEST(ChangezoneChooserRestSpecTest, NonLibraryTargetedChooserIsNotReadAsASearch)
{
    // The library-search reading of `Chooser$ Targeted` (target player is the searcher) is for a library origin only.
    const QString tail = QStringLiteral(" | Destination$ Exile | ChangeType$ Card | Chooser$ Targeted");
    EXPECT_FALSE(reasons(QStringLiteral("ValidTgts$ Player | Origin$ Graveyard") + tail).isEmpty());
    EXPECT_FALSE(reasons(QStringLiteral("ValidTgts$ Player | Origin$ Battlefield") + tail).isEmpty());
}

TEST(ChangezoneChooserRestSpecTest, OtherFormsStayManual)
{
    EXPECT_TRUE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ ChosenPlayer")).contains(kChooser));
    EXPECT_TRUE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ TriggeredPlayer")).contains(kChooser));
    EXPECT_FALSE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | Bogus$ 1")).isEmpty());
    EXPECT_FALSE(
        reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | OriginAlternative$ Graveyard"))
            .isEmpty());
    EXPECT_FALSE(reasons(kBase + QStringLiteral("Destination$ Battlefield | Chooser$ Targeted | RememberChanged$ True"))
                     .isEmpty());
}
