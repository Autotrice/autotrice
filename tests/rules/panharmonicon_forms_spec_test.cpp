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
    EXPECT_EQ(st.mode, PanharmoniconStatic::Mode::Entered);
    EXPECT_FALSE(faceVetoed(line));
}

TEST(PanharmoniconFormsSpecTest, CommaListedOtherValidCardIsSupported)
{
    const char *line = "Mode$ Panharmonicon | ValidCard$ Wolf.Other+YouCtrl,Battle.Other+YouCtrl | Description$ x";
    const PanharmoniconStatic st = parse(line);
    EXPECT_TRUE(st.isSupported());
    EXPECT_EQ(st.mode, PanharmoniconStatic::Mode::Any);
    EXPECT_FALSE(faceVetoed(line));
}

TEST(PanharmoniconFormsSpecTest, ConditionAndOtherModesStayManual)
{
    for (const char *line :
         {"Mode$ Panharmonicon | ValidCard$ Dwarf.YouCtrl | Condition$ EnduringStory | Description$ x",
          "Mode$ Panharmonicon | ValidMode$ ChangesZone,ChangesZoneAll | ValidCard$ Permanent.YouCtrl | "
          "ValidCause$ Land | Destination$ Battlefield | Condition$ EnduringStory",
          "Mode$ Panharmonicon | ValidMode$ SpellCast,SpellCopy,SpellCastOrCopy | ValidCard$ Permanent.YouCtrl | "
          "ValidCause$ Instant,Sorcery | ValidActivator$ You",
          "Mode$ Panharmonicon | ValidMode$ LifeGained | ValidPlayer$ You | ValidCard$ Permanent.YouCtrl",
          "Mode$ Panharmonicon | ValidCard$ Permanent.YouCtrl | ValidCause$ Land"}) {
        EXPECT_FALSE(parse(line).isSupported()) << line;
        EXPECT_TRUE(faceVetoed(line)) << line;
    }
}
