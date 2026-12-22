/** @file t8_011_for_each_loop_bodies_smaller_keys_part_test.cpp
 *  @brief T8-011: RepeatEach over cards reads every per-iteration amount key through the shared amount table
 *         (takesCountAmount), not a local two-entry list, so Draw/Mill/Discard NumCards, GainLife LifeAmount and
 *         ChangeZone ChangeNum that read the iteration's card become literals per iteration.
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

QString instantiated(const rules::RepeatEachPlan &plan, const QString &key, int power)
{
    const auto chain = plan.instantiateCard(2, [power](const QString &) { return power; });
    return chain.first().param(key);
}

} // namespace

TEST(T8_011ForEachLoopBodiesSmallerKeys, DrawMillAndDiscardNumCardsReadTheIterationsCard)
{
    for (const char *api : {"Draw", "Mill", "Discard"}) {
        const auto plan = planFor(QStringLiteral("DB$ %1 | Defined$ RememberedController | NumCards$ X").arg(api),
                                  "Remembered$CardPower");
        EXPECT_TRUE(plan.isSupported()) << api << ": " << plan.reasons.join(",").toStdString();
        EXPECT_EQ(instantiated(plan, "NumCards", 3), "3") << api;
    }
}

TEST(T8_011ForEachLoopBodiesSmallerKeys, GainLifeAndChangeZoneReadTheIterationsCard)
{
    auto plan = planFor("DB$ GainLife | Defined$ RememberedController | LifeAmount$ X", "Remembered$CardPower");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(instantiated(plan, "LifeAmount", 4), "4");

    plan = planFor("DB$ ChangeZone | Defined$ RememberedController | ChangeNum$ X", "Count$Remembered$CardToughness");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_EQ(instantiated(plan, "ChangeNum", 2), "2");
}

TEST(T8_011ForEachLoopBodiesSmallerKeys, AmountKeysOutsideTheSharedTableStillRefuse)
{
    // The shared table decides; a key it does not list stays .expr rather than being accepted by a local list.
    const auto plan = planFor("DB$ Tap | Defined$ RememberedController | Amount$ X", "Remembered$CardPower");
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Tap.Amount.expr")))
        << plan.reasons.join(",").toStdString();
}

TEST(T8_011ForEachLoopBodiesSmallerKeys, NonCardAmountsStillRefuse)
{
    // Only the card-amount shapes are read in the card branch; a plain remembered amount is not the iteration's.
    const auto plan = planFor("DB$ Draw | Defined$ RememberedController | NumCards$ X", "Remembered$Amount");
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Draw.NumCards.expr")))
        << plan.reasons.join(",").toStdString();
}
