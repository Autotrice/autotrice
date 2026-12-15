// A1: targets:none in rearrange_top.cpp: A1: targets:none in rearrange_top.cpp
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

QStringList reasons(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}

TEST(TargetsNoneRearrangeSpecTest, NoSubjectRearrangeDefaultsToYou)
{
    EXPECT_TRUE(supported("RearrangeTopOfLibrary | NumCards$ 3"));
    EXPECT_TRUE(supported("RearrangeTopOfLibrary | NumCards$ 3 | MayShuffle$ True"));
    EXPECT_FALSE(reasons("RearrangeTopOfLibrary | NumCards$ 3").contains(QStringLiteral("targets:none")));
}

TEST(TargetsNoneRearrangeSpecTest, NoSubjectRevealHandDefaultsToYou)
{
    EXPECT_TRUE(supported("RevealHand"));
    EXPECT_TRUE(supported("RevealHand | Look$ True"));
}

TEST(TargetsNoneRearrangeSpecTest, UntargetedDefinedFormsStaySupported)
{
    for (const char *form : {"You", "Self", "Remembered", "TriggeredCard"}) {
        const QByteArray a = QByteArray("RearrangeTopOfLibrary | NumCards$ 3 | Defined$ ") + form;
        EXPECT_FALSE(reasons(a.constData()).contains(QStringLiteral("targets:none"))) << form;
        const QByteArray b = QByteArray("RevealHand | Defined$ ") + form;
        EXPECT_FALSE(reasons(b.constData()).contains(QStringLiteral("targets:none"))) << form;
    }
}

TEST(TargetsNoneRearrangeSpecTest, OtherLimitsStayManual)
{
    EXPECT_FALSE(supported("RearrangeTopOfLibrary | NumCards$ 3 | RearrangePlayer$ Opponent"));
    EXPECT_FALSE(supported("RearrangeTopOfLibrary | NumCards$ 99"));
    EXPECT_FALSE(supported("RearrangeTopOfLibrary"));
}
