// ChangeText: swap a colour or basic land type word.
// Scripts are made-up cards.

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

namespace
{
const char *kTgt =
    "ChangeText | ValidTgts$ Card | TgtZone$ Stack,Battlefield | TgtPrompt$ Choose target | Duration$ Permanent | ";
bool changeText(const QString &words, const char *extra = "")
{
    return supported((QString::fromLatin1(kTgt) + words + QString::fromLatin1(extra)).toLatin1().constData());
}
} // namespace

TEST(ChangetextSpecTest, ColorWordForm)
{
    EXPECT_TRUE(changeText("ChangeColorWord$ Choose Choose"));
}

TEST(ChangetextSpecTest, BasicLandTypeForm)
{
    EXPECT_TRUE(changeText("ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType"));
}

TEST(ChangetextSpecTest, PermanentOnlyTargetIsAllowed)
{
    EXPECT_TRUE(supported("ChangeText | ValidTgts$ Permanent | Duration$ Permanent | ChangeColorWord$ Choose Choose"));
}

TEST(ChangetextSpecTest, OtherFormsStayManual)
{
    // #2441 reads a chosen creature type (`ChangeTypeWord$ ChooseCreatureType ChooseCreatureType`) now.
    EXPECT_TRUE(changeText("ChangeTypeWord$ ChooseCreatureType ChooseCreatureType"));
    // fixed words, both words at once, none, other durations, no target, other zones
    EXPECT_FALSE(changeText("ChangeColorWord$ Black Blue"));
    EXPECT_FALSE(
        changeText("ChangeColorWord$ Choose Choose | ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType"));
    EXPECT_FALSE(changeText("ForbiddenNewTypes$ Wall"));
    EXPECT_FALSE(supported("ChangeText | ValidTgts$ Card | Duration$ UntilEndOfTurn | ChangeColorWord$ Choose Choose"));
    EXPECT_FALSE(supported("ChangeText | Defined$ Self | Duration$ Permanent | ChangeColorWord$ Choose Choose"));
    EXPECT_FALSE(supported("ChangeText | ValidTgts$ Card | TgtZone$ Graveyard | Duration$ Permanent | "
                           "ChangeColorWord$ Choose Choose"));
}
