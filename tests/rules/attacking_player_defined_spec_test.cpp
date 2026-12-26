// Defined$ AttackingPlayer on a combat-damage trigger: the player whose combat it is. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport triggerOf(const char *trigger, const char *subLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Spirit\nPT:0/4\nT:") +
                         QString::fromLatin1(trigger) + QStringLiteral("\nSVar:Trig:") + QString::fromLatin1(subLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces.value(0)).abilities.value(0);
}
} // namespace

TEST(AttackingPlayerDefinedSpecTest, LoseLifeReadsAttackingPlayerOnCombatDamageToCard)
{
    const AbilitySupport support =
        triggerOf("Mode$ DamageDoneOnce | CombatDamage$ True | ValidTarget$ Card.Self | Execute$ Trig",
                  "DB$ LoseLife | Defined$ AttackingPlayer | LifeAmount$ X\nSVar:X:TriggerCount$DamageAmount");
    EXPECT_TRUE(support.supported) << support.reasons.join(",").toStdString();
}

TEST(AttackingPlayerDefinedSpecTest, NonCombatDamageStillRefusesAttackingPlayer)
{
    const AbilitySupport support =
        triggerOf("Mode$ DamageDoneOnce | ValidTarget$ Card.Self | Execute$ Trig",
                  "DB$ LoseLife | Defined$ AttackingPlayer | LifeAmount$ X\nSVar:X:TriggerCount$DamageAmount");
    EXPECT_FALSE(support.supported);
}
