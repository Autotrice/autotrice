// t8-645: DamageAll / DealDamage `DamageSource$ Remembered` (the one card an earlier link remembered) is read, in the
// made-up scripts below. Other sources that are not read stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line));
}
} // namespace

TEST(T8_645DamageSource, RememberedSourceOnDamageAllIsRead)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral(
                              "DB$ DamageAll | ValidCards$ Creature.!IsRemembered | ValidPlayers$ Player | NumDmg$ 2 | "
                              "DamageSource$ Remembered"))
                    .isEmpty());
}

TEST(T8_645DamageSource, RememberedSourceOnDealDamageIsRead)
{
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("DB$ DealDamage | Defined$ Player.Opponent | NumDmg$ 2 | DamageSource$ Remembered"))
            .isEmpty());
}

TEST(T8_645DamageSource, AnUnreadSourceStaysRefused)
{
    EXPECT_FALSE(reasonsOf(QStringLiteral("DB$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Imprinted"))
                     .isEmpty());
}
