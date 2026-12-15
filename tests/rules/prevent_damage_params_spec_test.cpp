// PreventDamage DividedAsYouChoose: a prevention shield whose total is divided among several targets.
// PreventionSubAbility / ShieldEffectTarget stay manual. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.size() != 1) {
        return {QStringLiteral("no single ability")};
    }
    return s.abilities[0].reasons;
}

::testing::AssertionResult supportedResult(const char *ability, const char *extra = "")
{
    const QStringList reasons = reasonsOf(ability, extra);
    if (reasons.isEmpty()) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << reasons.join(QLatin1Char(',')).toStdString();
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

TEST(PreventDamageParamsSpecTest, DividedLiteralTotalOverTargetsIsSupported)
{
    EXPECT_TRUE(supportedResult("PreventDamage | ValidTgts$ Any | TargetMax$ 3 | DividedAsYouChoose$ 3"));
    EXPECT_TRUE(supported("PreventDamage | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | Amount$ 4 | "
                          "DividedAsYouChoose$ 4"));
}

TEST(PreventDamageParamsSpecTest, DividedComputedTotalIsSupported)
{
    EXPECT_TRUE(
        supportedResult("PreventDamage | ValidTgts$ Any | TargetMax$ 3 | DividedAsYouChoose$ X", "SVar:X:Number$3\n"));
}

TEST(PreventDamageParamsSpecTest, DividedNeedsTargetsAndAReadableTotal)
{
    // Only divided among targets.
    EXPECT_FALSE(supported("PreventDamage | Defined$ You | DividedAsYouChoose$ 3"));
    EXPECT_FALSE(supported("PreventDamage | Defined$ Self | DividedAsYouChoose$ 3"));
    // A total the server can't read, or less than 1.
    EXPECT_FALSE(supported("PreventDamage | ValidTgts$ Any | TargetMax$ 2 | DividedAsYouChoose$ Z"));
    EXPECT_FALSE(supported("PreventDamage | ValidTgts$ Any | TargetMax$ 2 | DividedAsYouChoose$ 0"));
    EXPECT_FALSE(supported("PreventDamage | ValidTgts$ Any | TargetMax$ 2 | DividedAsYouChoose$ All"));
    // "Prevent all" can't be divided.
    EXPECT_FALSE(supported("PreventDamage | ValidTgts$ Any | TargetMax$ 2 | Amount$ All | DividedAsYouChoose$ 3"));
}

TEST(PreventDamageParamsSpecTest, DividedReasonNamesTheParameter)
{
    const QStringList reasons = reasonsOf("PreventDamage | Defined$ You | DividedAsYouChoose$ 3");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:PreventDamage.DividedAsYouChoose")))
        << reasons.join(",").toStdString();
}

TEST(PreventDamageParamsSpecTest, UndividedShieldsAreUnchanged)
{
    EXPECT_TRUE(supported("PreventDamage | ValidTgts$ Any | Amount$ 3"));
    EXPECT_TRUE(supported("PreventDamage | Defined$ Self | Amount$ All"));
}

TEST(PreventDamageParamsSpecTest, PreventionSubAbilityAndShieldEffectTargetStayManual)
{
    const QStringList sub = reasonsOf("PreventDamage | ValidTgts$ Any | Amount$ 2 | PreventionSubAbility$ DBGain",
                                      "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n");
    EXPECT_TRUE(sub.contains(QStringLiteral("param:PreventDamage.PreventionSubAbility")))
        << sub.join(",").toStdString();
    const QStringList shield = reasonsOf("PreventDamage | ValidTgts$ Any | Amount$ 2 | ShieldEffectTarget$ You");
    EXPECT_TRUE(shield.contains(QStringLiteral("param:PreventDamage.ShieldEffectTarget")))
        << shield.join(",").toStdString();
    // Not rescued by a divided total either.
    EXPECT_FALSE(supported("PreventDamage | ValidTgts$ Any | TargetMax$ 2 | DividedAsYouChoose$ 2 | "
                           "PreventionSubAbility$ DBGain",
                           "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"));
}
