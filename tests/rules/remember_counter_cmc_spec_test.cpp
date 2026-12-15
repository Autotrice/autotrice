// Counter | RememberCounteredCMC$, Count$RememberedNumber, and DelayedTrigger | RememberNumber$ (Mana Drain shape).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\n") + body + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(RememberCounterCmcSpecTest, CounterThenTokensReadsRememberedNumber)
{
    const FaceSupport s =
        supportOf(QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ True | "
                                 "SubAbility$ DBToken\n"
                                 "SVar:DBToken:DB$ Token | TokenScript$ c_1_1_a_thopter_flying | TokenAmount$ X | "
                                 "SubAbility$ DBCleanup\n"
                                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                                 "SVar:X:Count$RememberedNumber"));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}

TEST(RememberCounterCmcSpecTest, CounterThenDelayedPhaseManaIsSupported)
{
    const FaceSupport s =
        supportOf(QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ True | "
                                 "SubAbility$ DBDelay\n"
                                 "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1 | ValidPlayer$ You | "
                                 "RememberNumber$ True | Execute$ TrigMana | SubAbility$ DBCleanup\n"
                                 "SVar:TrigMana:DB$ Mana | Produced$ C | Amount$ X\n"
                                 "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                                 "SVar:X:Count$RememberedNumber"));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1Char(',')).toStdString();
}

TEST(RememberCounterCmcSpecTest, OtherValuesStayManual)
{
    const FaceSupport s =
        supportOf(QStringLiteral("A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | RememberCounteredCMC$ Maybe"));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
