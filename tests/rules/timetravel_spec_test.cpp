// TimeTravel: add or remove a time counter on each suspended card or permanent.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability)
{
    const FaceSupport s = supportOf(ability);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(TimetravelSpecTest, BareTimeTravelIsSupported)
{
    EXPECT_TRUE(supported("TimeTravel | SpellDescription$ Time travel."));
}

TEST(TimetravelSpecTest, ChainedAfterAnotherLinkIsSupported)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBTime\n"
                                        "SVar:DBTime:DB$ TimeTravel\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}

TEST(TimetravelSpecTest, TargetsStayManual)
{
    EXPECT_FALSE(supported("TimeTravel | ValidTgts$ Player"));
}

TEST(TimetravelSpecTest, UnknownParametersStayManual)
{
    const FaceSupport s = supportOf("TimeTravel | Bogus$ 3");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
