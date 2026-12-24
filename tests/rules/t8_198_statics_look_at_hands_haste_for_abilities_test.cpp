/** @file t8_198_statics_look_at_hands_haste_for_abilities_test.cpp
 *  @brief A printed `S:Mode$ IgnoreHexproof` line on a permanent (Glaring Spotlight, Kaya, Bane of the Dead, Nowhere
 *         to Run) is read; the hand-reveal and as-if-haste statics stay manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:3\nTypes:Artifact\nS:") + QString::fromLatin1(staticLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8StaticsIgnoreHexproof, PrintedLinesAreSupported)
{
    EXPECT_FALSE(supportOf("Mode$ IgnoreHexproof | Activator$ You | ValidEntity$ Creature.OppCtrl").vetoedByStatic);
    EXPECT_FALSE(
        supportOf("Mode$ IgnoreHexproof | Activator$ You | ValidEntity$ Permanent.OppCtrl,Opponent").vetoedByStatic);
    EXPECT_FALSE(supportOf("Mode$ IgnoreHexproof | ValidEntity$ Creature.OppCtrl").vetoedByStatic);
}

TEST(T8StaticsIgnoreHexproof, UnreadableFormsStayManual)
{
    EXPECT_TRUE(
        supportOf("Mode$ IgnoreHexproof | Activator$ Player.IsRemembered | ValidEntity$ Opponent").vetoedByStatic);
    EXPECT_TRUE(
        supportOf("Mode$ IgnoreHexproof | Activator$ You | ValidEntity$ Creature.OppCtrl | Bogus$ X").vetoedByStatic);
    EXPECT_TRUE(supportOf("Mode$ IgnoreHexproof | Activator$ You").vetoedByStatic);
}

TEST(T8StaticsIgnoreHexproof, HandRevealAndAsIfHasteStayManual)
{
    EXPECT_TRUE(supportOf("Mode$ Continuous | AffectedZone$ Hand | MayLookAt$ Player").vetoedByStatic);
    EXPECT_TRUE(
        supportOf("Mode$ ActivateAbilityAsIfHaste | ValidCard$ Creature.YouCtrl+inZoneBattlefield").vetoedByStatic);
}
