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
    // Skipped by this slice (already supported): an untargeted pick by an opponent-named single player.
    EXPECT_TRUE(reasons("Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | Hidden$ True | "
                        "Mandatory$ True | DefinedPlayer$ You | Chooser$ You")
                    .isEmpty());
    // Another player's pick from a library stays manual.
    EXPECT_TRUE(reasons("Origin$ Library | Destination$ Exile | ChangeType$ Card | ChangeNum$ 1 | "
                        "DefinedPlayer$ Opponent | Chooser$ You | Shuffle$ True")
                    .contains(kChooser));
}
