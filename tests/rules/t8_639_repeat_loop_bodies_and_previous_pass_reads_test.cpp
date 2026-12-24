/** @file t8_639_repeat_loop_bodies_and_previous_pass_reads_test.cpp
 *  @brief RepeatEach over players: a pump amount read from the pass player's counters is left to the resolver.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &body, const QString &x)
{
    const QMap<QString, QString> svars{{"DBDebuff", body}, {"X", x}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Opponent | RepeatSubAbility$ DBDebuff"), svars);
}

} // namespace

TEST(T8639RepeatLoopBodies, PumpAllFromThePassPlayersCountersIsAccepted)
{
    const auto plan = planFor("DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ -X | NumDef$ -X",
                              "PlayerCountRemembered$Counters.Poison");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    const auto chain = plan.instantiate(2, [](const QString &) { return 0; });
    EXPECT_EQ(chain.first().param("NumAtt"), "-X");
}

TEST(T8639RepeatLoopBodies, OtherLinksStillRefuseTheCounterRead)
{
    const auto plan = planFor("DB$ Pump | Defined$ Self | NumAtt$ -X", "PlayerCountRemembered$Counters.Poison");
    EXPECT_FALSE(plan.isSupported());
}
