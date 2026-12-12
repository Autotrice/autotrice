/** @file repeat_each_card_amount_test.cpp
 *  @brief RepeatEach over cards: LoseLife LifeAmount$ and DealDamage NumDmg$ that read the iteration's card
 *         (`Remembered$CardPower | CardToughness | CardManaCost`) become literals per iteration; other shapes refuse.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &sub, const QString &x)
{
    const QMap<QString, QString> svars{{"DBA", sub}, {"X", x}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"), svars);
}

QString valueOf(const QList<rules::ScriptAbility> &chain, const QString &key)
{
    return chain.first().param(key);
}

} // namespace

TEST(RepeatEachCardAmount, LoseLifeReadsThePowerOfEachCard)
{
    const auto plan = planFor("DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X", "Remembered$CardPower");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const auto chain = plan.instantiateCard(3, [](const QString &stat) { return stat == "CardPower" ? 5 : 0; });
    EXPECT_EQ(valueOf(chain, "LifeAmount"), "5");
    EXPECT_EQ(valueOf(chain, "Defined"), "RepeatEachPlayer:3");
    EXPECT_EQ(valueOf(plan.instantiateCard(-1), "LifeAmount"), "1") << "the support check reads 1";
}

TEST(RepeatEachCardAmount, DealDamageReadsToughnessAndManaValueAndClampsAtZero)
{
    auto plan = planFor("DB$ DealDamage | Defined$ RememberedController | DamageSource$ Remembered | NumDmg$ X",
                        "Count$Remembered$CardToughness");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.damageFromCard);
    EXPECT_EQ(valueOf(plan.instantiateCard(0, [](const QString &) { return 4; }), "NumDmg"), "4");
    EXPECT_EQ(valueOf(plan.instantiateCard(0, [](const QString &) { return -2; }), "NumDmg"), "0");
    plan = planFor("DB$ DealDamage | Defined$ RememberedController | NumDmg$ X", "Remembered$CardManaCost");
    ASSERT_TRUE(plan.isSupported());
    EXPECT_EQ(plan.amounts.first().stat, "CardManaCost");
}

TEST(RepeatEachCardAmount, UnsupportedExpressionsAndKeysRefuse)
{
    EXPECT_FALSE(planFor("DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X", "Remembered$CardPower/Plus.1")
                     .isSupported());
    EXPECT_FALSE(planFor("DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X", "Remembered$Colors")
                     .isSupported());
    EXPECT_FALSE(planFor("DB$ Draw | Defined$ RememberedController | NumCards$ X", "Remembered$CardPower")
                     .isSupported())
        << "only LoseLife and DealDamage amounts are read";
}
