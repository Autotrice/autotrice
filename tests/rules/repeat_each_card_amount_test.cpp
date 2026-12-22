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

TEST(RepeatEachCardAmount, OtherCardReadsAreLeftToTheResolver)
{
    // #2545 (T8-439): an amount of the iteration card that the plan can't bake but the shared amount reader can is
    // left in the link; the resolver reads it while it plans each pass, with that pass's card framed as the
    // remembered one.
    for (const char *x : {"Remembered$CardPower/Plus.1", "Remembered$Colors"}) {
        const auto plan = planFor("DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X", x);
        ASSERT_TRUE(plan.isSupported()) << x << ": " << plan.reasons.join(",").toStdString();
        EXPECT_TRUE(plan.amounts.isEmpty()) << x << ": nothing is baked";
        const auto chain = plan.instantiateCard(3);
        EXPECT_EQ(valueOf(chain, "LifeAmount"), "X") << x;
        EXPECT_EQ(valueOf(chain, "Defined"), "RepeatEachPlayer:3") << x;
    }
}

TEST(RepeatEachCardAmount, AStatLeftToTheResolverAfterAPumpInThePassStaysManual)
{
    // The deferred amount is read while the resolver plans the pass, before the Pump ahead of it has run.
    const QMap<QString, QString> svars{{"DBA", "DB$ Pump | Defined$ Remembered | NumAtt$ +2 | SubAbility$ DBLose"},
                                       {"DBLose", "DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X"},
                                       {"X", "Remembered$CardPower/Plus.1"}};
    const auto plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"), svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:LoseLife.LifeAmount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachCardAmount, ACounterCountLeftToTheResolverAfterAPutCounterInThePassStaysManual)
{
    // The same for the card's counters: the pass's PutCounter has not run when X is read.
    const QMap<QString, QString> svars{
        {"DBA", "DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBLose"},
        {"DBLose", "DB$ LoseLife | Defined$ RememberedController | LifeAmount$ X"},
        {"X", "Remembered$CardCounters.P1P1"}};
    const auto plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA"), svars);
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:LoseLife.LifeAmount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

TEST(RepeatEachCardAmount, UnsupportedKeysRefuse)
{
    EXPECT_FALSE(planFor("DB$ Tap | Defined$ RememberedController | Amount$ X", "Remembered$CardPower").isSupported())
        << "a key outside the shared amount table is not read";
}
