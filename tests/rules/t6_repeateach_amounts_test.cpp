/** @file t6_repeateach_amounts_test.cpp
 *  @brief t6-repeateach-amounts (second pass): an inner amount whose SVar is a count of the iteration's cards is
 *         evaluated once per iteration, in any zone the count reads and with a named SVar in its math. Uses
 *         made-up scripts shaped like the real cards.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

const QString kRepeat = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");

rules::RepeatEachPlan planFor(const QString &sub, const QMap<QString, QString> &svars = {})
{
    QMap<QString, QString> all = svars;
    all.insert(QStringLiteral("DBA"), sub);
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), all);
}

} // namespace

TEST(RepeatEachAmountsT6, AHandCountOfTheIterationPlayerIsReadPerIteration)
{
    // Stormbreath Dragon: each opponent is dealt damage equal to the cards in their hand.
    const rules::RepeatEachPlan plan =
        planFor("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X",
                {{QStringLiteral("X"), QStringLiteral("Count$ValidHand Card.RememberedPlayerCtrl")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
    const auto first = plan.instantiate(1, [](const QString &) { return 2; });
    const auto second = plan.instantiate(2, [](const QString &) { return 5; });
    EXPECT_EQ(first.first().param("NumDmg"), "2");
    EXPECT_EQ(second.first().param("NumDmg"), "5");
}

TEST(RepeatEachAmountsT6, ANamedOperandInTheCountsMathIsSupported)
{
    // Spiteful Repossession: the difference between that player's lands and yours.
    const rules::RepeatEachPlan plan =
        planFor("DB$ DealDamage | Defined$ Remembered | NumDmg$ Y",
                {{QStringLiteral("X"), QStringLiteral("Count$Valid Land.YouCtrl")},
                 {QStringLiteral("Y"), QStringLiteral("Count$Valid Land.RememberedPlayerCtrl/Minus.X")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachAmountsT6, ANamedOperandThatReadsTheChainIsLeftToTheResolver)
{
    // The math operand reads what an earlier link remembered: the plan cannot bake it, but the resolver reads it
    // while the pass runs, with the pass subject framed.
    const rules::RepeatEachPlan plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ Y",
                {{QStringLiteral("R"), QStringLiteral("Remembered$Amount")},
                 {QStringLiteral("Y"), QStringLiteral("Count$Valid Land.RememberedPlayerCtrl/Minus.R")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}

TEST(RepeatEachAmountsT6, APlayerCountOfTheIterationPlayersCardsIsSupported)
{
    // Batwing Brume: "you" in the selector is the player the iteration is on.
    const rules::RepeatEachPlan plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X",
                {{QStringLiteral("X"), QStringLiteral("PlayerCountRemembered$Valid Creature.YouCtrl+attacking")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachAmountsT6, TheBareRememberedPlayerIsTheIterationsPlayer)
{
    // Within Range: creatures attacking the player the iteration is on.
    const rules::RepeatEachPlan plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X",
                {{QStringLiteral("X"), QStringLiteral("Count$Valid Creature.attacking RememberedPlayer")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachAmountsT6, AConditionOnTheIterationCountIsReadPerIteration)
{
    // Spiteful Repossession's ConditionCheckSVar$ Y: the damage runs only when it is positive.
    const rules::RepeatEachPlan plan =
        planFor("DB$ DealDamage | Defined$ Remembered | NumDmg$ Y | ConditionCheckSVar$ Y",
                {{QStringLiteral("X"), QStringLiteral("Count$Valid Land.YouCtrl")},
                 {QStringLiteral("Y"), QStringLiteral("Count$Valid Land.RememberedPlayerCtrl/Minus.X")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const auto first = plan.instantiate(3, [](const QString &) { return 4; });
    ASSERT_EQ(first.size(), 1);
    EXPECT_EQ(first.first().param("NumDmg"), "4");
    // The gate is measured from the iteration's own count, not from the SVar's unreadable text.
    EXPECT_NE(first.first().param("ConditionCheckSVar"), "Y");
}

TEST(RepeatEachAmountsT6, RememberedLkiPowerIsLeftToTheResolver)
{
    // Olórin's Searing Light reads the exiled creature's last known power through a Valid filter:
    // `RememberedLKI$Valid <sel>$CardPower` is a list property the amount reader knows, and the pass frame
    // supplies the player by the time the link is planned, so the amount is left as written.
    const rules::RepeatEachPlan plan =
        planFor("DB$ DealDamage | Defined$ Player.IsRemembered | NumDmg$ X",
                {{QStringLiteral("X"), QStringLiteral("RememberedLKI$Valid Card.RememberedPlayerCtrl$CardPower")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}

TEST(RepeatEachAmountsT6, ACardRepeatCountOfTheIterationCardIsLeftToTheResolver)
{
    // Baki's Curse repeats over creatures; the count is of the Auras attached to the creature the pass is on, which
    // the pass frame supplies while the chain runs.
    const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ DBA")),
        {{QStringLiteral("DBA"), QStringLiteral("DB$ DealDamage | Defined$ Remembered | NumDmg$ X")},
         {QStringLiteral("X"), QStringLiteral("Count$Valid Aura.AttachedTo Creature.IsRemembered/Times.2")}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    EXPECT_TRUE(plan.amounts.isEmpty());
}
