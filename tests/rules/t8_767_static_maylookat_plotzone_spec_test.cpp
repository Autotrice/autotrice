/** @file t8_767_static_maylookat_plotzone_spec_test.cpp
 *  @brief A shared hand reveal of `Affected$ Card.YouOwn` is read as the controller's own hand; `Mode$ PlotZone`
 *         stays manual.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
LookTopStatic lookOf(const char *line)
{
    return LookTopStatic::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool vetoed(const char *staticLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:3\nTypes:Artifact\nS:") + QString::fromUtf8(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoedByStatic;
}
} // namespace

TEST(T8StaticMayLookAtHandOwn, OwnHandRevealIsRead)
{
    const char *line = "Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.YouOwn | MayLookAt$ Player";
    const LookTopStatic spec = lookOf(line);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.handScope, LookTopStatic::HandScope::Own);
    EXPECT_FALSE(vetoed(line));
}

TEST(T8StaticMayLookAtHandOwn, OtherScopesUnchanged)
{
    EXPECT_EQ(lookOf("Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.OppOwn | MayLookAt$ Player").handScope,
              LookTopStatic::HandScope::Opponents);
    EXPECT_EQ(lookOf("Mode$ Continuous | AffectedZone$ Hand | MayLookAt$ Player").handScope,
              LookTopStatic::HandScope::All);
}

TEST(T8StaticMayLookAtHandOwn, UnreadableFormsStayManual)
{
    // a private look at a hand has no event to stand on
    EXPECT_TRUE(vetoed("Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.YouOwn | MayLookAt$ You"));
    EXPECT_TRUE(vetoed("Mode$ Continuous | AffectedZone$ Hand | Affected$ Card.YouOwn+Creature | MayLookAt$ Player"));
}

TEST(T8StaticPlotZone, OnlyTheTopCardOfTheOwnLibraryIsRead)
{
    // Fblthp, Lost on the Range, read since #4309.
    EXPECT_FALSE(vetoed("Mode$ PlotZone | ValidCard$ Card.TopLibrary+YouCtrl+nonLand"));
    EXPECT_TRUE(vetoed("Mode$ PlotZone | ValidCard$ Card.TopLibrary+nonLand"));
    EXPECT_TRUE(vetoed("Mode$ PlotZone | ValidCard$ Card.YouCtrl+nonLand"));
}
