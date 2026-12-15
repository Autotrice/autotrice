// A1: targets:none in fight.cpp. A Fight with no ValidTgts$ names its fighters with Defined$: the untargeted forms the
// server resolves exactly (Self, Remembered, TriggeredCard, the Targeted carry) are accepted, and a fight that names
// no fighter at all reads Defined$ Self as every other no-subject effect does. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    const FaceSupport s = check(ability, extra);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(TargetsNoneFightSpecTest, NoSubjectFightIsNoLongerTargetsNone)
{
    EXPECT_FALSE(reasons("Fight").contains(QStringLiteral("targets:none")));
}

TEST(TargetsNoneFightSpecTest, UntargetedDefinedFormsAreSupported)
{
    for (const char *form : {"Self", "Remembered", "TriggeredCard", "Targeted", "ParentTarget"}) {
        const QByteArray ability = QByteArray("Fight | Defined$ ") + form;
        EXPECT_FALSE(reasons(ability.constData()).contains(QStringLiteral("targets:none"))) << form;
    }
}

TEST(TargetsNoneFightSpecTest, TargetedFightStillNeedsTwoCreatures)
{
    EXPECT_TRUE(supported("Fight | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2"));
    EXPECT_FALSE(supported("Fight | ValidTgts$ Creature | TargetMin$ 3 | TargetMax$ 3"));
}

TEST(TargetsNoneFightSpecTest, UnreadDefinedFormsStayRefused)
{
    EXPECT_FALSE(supported("Fight | Defined$ Bogus"));
    EXPECT_FALSE(supported("Fight | Defined$ Valid Creature.YouCtrl"));
}
