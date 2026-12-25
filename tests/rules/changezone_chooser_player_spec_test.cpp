// B2: ChangeZone Chooser and DefinedPlayer: `Chooser$ You` / `DefinedPlayer$ You` on a targeted card move.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ChangeZone | ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("no ability")};
}

const char *kRaise = "Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | ";
QString line(const char *extra)
{
    return QString::fromLatin1(kRaise) + QString::fromLatin1(extra);
}
const QString kChooser = QStringLiteral("param:ChangeZone.Chooser");
const QString kPlayer = QStringLiteral("param:ChangeZone.DefinedPlayer");
} // namespace

TEST(ChangezoneChooserPlayerSpecTest, YouRestatesWhoPicksTheTargets)
{
    EXPECT_TRUE(reasons(kRaise).isEmpty()); // positive control
    EXPECT_TRUE(reasons(line("Chooser$ You").toLatin1().constData()).isEmpty());
    EXPECT_TRUE(reasons(line("DefinedPlayer$ You").toLatin1().constData()).isEmpty());
    EXPECT_TRUE(reasons(line("Chooser$ You | DefinedPlayer$ You").toLatin1().constData()).isEmpty());
}

TEST(ChangezoneChooserPlayerSpecTest, OtherPlayersOnATargetedCardMoveStayManual)
{
    EXPECT_TRUE(reasons(line("Chooser$ Opponent").toLatin1().constData()).contains(kChooser));
    EXPECT_TRUE(
        reasons("Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature | Chooser$ Opponent").contains(kChooser));
    EXPECT_TRUE(
        reasons("Origin$ Graveyard | Destination$ Hand | Defined$ Targeted | Chooser$ Opponent").contains(kChooser));
    EXPECT_TRUE(reasons(line("Chooser$ Targeted").toLatin1().constData()).contains(kChooser));
    EXPECT_TRUE(reasons(line("DefinedPlayer$ Opponent").toLatin1().constData()).contains(kPlayer));
    EXPECT_TRUE(reasons(line("DefinedPlayer$ True").toLatin1().constData()).contains(kPlayer));
}

TEST(ChangezoneChooserPlayerSpecTest, ChooserYouKeepsTheRestOfTheLineChecked)
{
    // Chooser$ You must not hide another unsupported parameter on the same link.
    EXPECT_FALSE(reasons(line("Chooser$ You | Bogus$ 1").toLatin1().constData()).isEmpty());
}

TEST(ChangezoneChooserPlayerSpecTest, FormsThatAlreadyWorkStayAutomated)
{
    // Skipped by this slice (already supported): an untargeted pick by the named single player.
    EXPECT_TRUE(reasons("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | Hidden$ True | "
                        "Mandatory$ True | DefinedPlayer$ You | Chooser$ You")
                    .isEmpty());
}

namespace
{
const char *kSearch = "Origin$ Library | ChangeType$ Card | ChangeNum$ 1 | Shuffle$ True | ";
QString search(const char *destination, const char *extra)
{
    return QString::fromLatin1(kSearch) + QStringLiteral("Destination$ ") + QString::fromLatin1(destination) +
           QStringLiteral(" | ") + QString::fromLatin1(extra);
}
} // namespace

TEST(ChangezoneChooserPlayerSpecTest, ChooserSearchesAnotherPlayersLibrary)
{
    for (const char *destination : {"Exile", "Graveyard", "Hand"}) {
        EXPECT_TRUE(
            reasons(search(destination, "DefinedPlayer$ Opponent | Chooser$ You").toLatin1().constData()).isEmpty())
            << destination;
        EXPECT_TRUE(
            reasons(search(destination, "DefinedPlayer$ You | Chooser$ Opponent").toLatin1().constData()).isEmpty())
            << destination;
    }
}

TEST(ChangezoneChooserPlayerSpecTest, OtherChooserSearchPutsThePickOntoTheOwnersBattlefield)
{
    for (const char *who : {"DefinedPlayer$ Opponent | Chooser$ You", "DefinedPlayer$ You | Chooser$ Opponent"}) {
        EXPECT_TRUE(reasons(search("Battlefield", who).toLatin1().constData()).isEmpty()) << who;
    }
}

TEST(ChangezoneChooserPlayerSpecTest, TheCasterTakesTheCardTheyFindInAnotherLibrary)
{
    // #2956: the card enters under the caster's control.
    EXPECT_TRUE(
        reasons(
            search("Battlefield", "DefinedPlayer$ Opponent | Chooser$ You | GainControl$ True").toLatin1().constData())
            .isEmpty());
}

TEST(ChangezoneChooserPlayerSpecTest, OtherChooserSearchShapesStayManual)
{
    // An opponent picks a card from the caster's library that the caster takes: not read.
    EXPECT_TRUE(
        reasons(
            search("Battlefield", "DefinedPlayer$ You | Chooser$ Opponent | GainControl$ True").toLatin1().constData())
            .contains(kChooser));
    // A chooser the server can't name stays manual.
    EXPECT_TRUE(reasons(search("Exile", "DefinedPlayer$ Opponent | Chooser$ Targeted").toLatin1().constData())
                    .contains(kChooser));
    EXPECT_TRUE(reasons(search("Exile", "DefinedPlayer$ Opponent | Chooser$ Remembered").toLatin1().constData())
                    .contains(kChooser));
}

TEST(ChangezoneChooserPlayerSpecTest, OpponentChoosesAnUntargetedPick)
{
    EXPECT_TRUE(reasons("Origin$ Hand | Destination$ Exile | ChangeType$ Card | Hidden$ True | Mandatory$ True | "
                        "Chooser$ Opponent")
                    .isEmpty());
    EXPECT_TRUE(reasons("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | Hidden$ True | "
                        "Mandatory$ True | DefinedPlayer$ You | Chooser$ Player.Opponent")
                    .isEmpty());
}

TEST(ChangezoneChooserPlayerSpecTest, OtherChooserPutsThePickOnTopOrBottomOfTheOwnersLibrary)
{
    for (const char *position : {"0", "-1"}) {
        const QString top = QStringLiteral("LibraryPosition$ ") + QString::fromLatin1(position);
        for (const char *who : {"DefinedPlayer$ Opponent | Chooser$ You", "DefinedPlayer$ You | Chooser$ Opponent"}) {
            const QString extra = QString::fromLatin1(who) + QStringLiteral(" | ") + top;
            EXPECT_TRUE(reasons(search("Library", extra.toLatin1().constData()).toLatin1().constData()).isEmpty())
                << extra.toStdString();
            const QString ordered = extra + QStringLiteral(" | Reorder$ True | ChangeNum$ 2");
            EXPECT_TRUE(reasons(search("Library", ordered.toLatin1().constData()).toLatin1().constData()).isEmpty())
                << ordered.toStdString();
        }
    }
}

TEST(ChangezoneChooserPlayerSpecTest, OtherChooserLibraryShapesTheServerDoesNotReadStayManual)
{
    // Reorder$ into a hand, a remembered or tapped library move, an odd position, and OriginAlternative$.
    EXPECT_TRUE(reasons(search("Hand", "DefinedPlayer$ Opponent | Chooser$ You | Reorder$ True").toLatin1().constData())
                    .contains(kChooser));
    EXPECT_TRUE(reasons(search("Library", "DefinedPlayer$ Opponent | Chooser$ You | LibraryPosition$ 0 | "
                                          "RememberChanged$ True")
                            .toLatin1()
                            .constData())
                    .contains(kChooser));
    EXPECT_TRUE(
        reasons(search("Library", "DefinedPlayer$ Opponent | Chooser$ You | LibraryPosition$ 2").toLatin1().constData())
            .contains(kChooser));
    EXPECT_TRUE(reasons(search("Exile", "DefinedPlayer$ Opponent | Chooser$ You | OriginAlternative$ Graveyard")
                            .toLatin1()
                            .constData())
                    .contains(kChooser));
}
