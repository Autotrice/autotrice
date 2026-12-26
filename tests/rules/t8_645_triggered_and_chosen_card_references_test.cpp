// t8-645: DamageAll / DealDamage `DamageSource$ Remembered` (the one card an earlier link remembered) is read, in the
// made-up scripts below. Other sources that are not read stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line));
}

QStringList spellReasons(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).abilities.value(0).reasons;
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
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("DB$ DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ ThisTargetedCard"))
            .isEmpty());
}

TEST(T8_645DamageSource, RememberedSourceWithNothingRememberingStaysRefused)
{
    EXPECT_TRUE(spellReasons("DamageAll | ValidCards$ Creature | NumDmg$ 2 | DamageSource$ Remembered")
                    .contains(QStringLiteral("defined:DamageAll.Remembered-without-producer")));
}
