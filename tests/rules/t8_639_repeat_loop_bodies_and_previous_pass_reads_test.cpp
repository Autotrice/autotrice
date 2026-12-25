/** @file t8_639_repeat_loop_bodies_and_previous_pass_reads_test.cpp
 *  @brief RepeatEach over players: an amount read from the pass player's counters is refused.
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

// #3232: the resolver works the amount out before an earlier Poison link has given its counters.
TEST(T8639RepeatLoopBodies, PumpAllFromThePassPlayersCountersIsRefused)
{
    const auto plan = planFor("DB$ PumpAll | ValidCards$ Creature.RememberedPlayerCtrl | NumAtt$ -X | NumDef$ -X",
                              "PlayerCountRemembered$Counters.Poison");
    EXPECT_EQ(plan.reasons, (QStringList{"repeat:PumpAll.NumAtt.expr", "repeat:PumpAll.NumDef.expr"}))
        << plan.reasons.join(",").toStdString();
}

TEST(T8639RepeatLoopBodies, OtherLinksStillRefuseTheCounterRead)
{
    const auto plan = planFor("DB$ Pump | Defined$ Self | NumAtt$ -X", "PlayerCountRemembered$Counters.Poison");
    EXPECT_FALSE(plan.isSupported());
}
