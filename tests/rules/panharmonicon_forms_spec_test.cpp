// Panharmonicon statics: ValidCause Land, comma-listed ValidCard, and the forms that stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
PanharmoniconStatic parse(const char *line)
{
    return PanharmoniconStatic::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

bool faceVetoed(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:4\nTypes:Artifact\nS:") + QString::fromLatin1(staticLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoed;
}
} // namespace

TEST(PanharmoniconFormsSpecTest, LandCauseEnteringFormIsSupported)
{
    const char *line = "Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
                       "ValidCause$ Land | Destination$ Battlefield | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported());
    EXPECT_EQ(st.cause, PanharmoniconStatic::Cause::Moved);
    EXPECT_EQ(st.destinationZones, QStringList{"table"});
    EXPECT_FALSE(faceVetoed(line));
}

TEST(PanharmoniconFormsSpecTest, CommaListedOtherValidCardIsSupported)
{
    const char *line = "Mode$ Panharmonicon | ValidCard$ Wolf.Other+YouCtrl,Battle.Other+YouCtrl | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported());
    EXPECT_TRUE(st.modes.isEmpty());
    EXPECT_FALSE(faceVetoed(line));
}
