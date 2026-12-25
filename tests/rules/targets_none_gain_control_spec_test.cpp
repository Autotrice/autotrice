// A1: targets:none in gain_control.cpp: A1: targets:none in gain_control.cpp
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

TEST(TargetsNoneGainControlSpecTest, NoSubjectReadsSelf)
{
    EXPECT_TRUE(supported("GainControl | NewController$ You | LoseControl$ LeavesPlay"));
    EXPECT_TRUE(supported("GainControl | NewController$ ParentTarget"));
    EXPECT_TRUE(supported("GainControl | NewController$ Opponent")); // automated by #3398
}

TEST(TargetsNoneGainControlSpecTest, NamedFormsStillRead)
{
    EXPECT_TRUE(supported("GainControl | Defined$ Self | NewController$ You"));
    // The card a ChooseCard link kept, read by the shared Defined reader (automated by #2137).
    EXPECT_TRUE(supported("GainControl | Defined$ ChosenCard | NewController$ You"));
}

TEST(TargetsNoneGainControlSpecTest, UnsupportedStaysRefused)
{
    EXPECT_FALSE(supported("GainControl | Defined$ Bogus | NewController$ You"));
    EXPECT_FALSE(supported("GainControl | NewController$ NonsenseController"));
}
