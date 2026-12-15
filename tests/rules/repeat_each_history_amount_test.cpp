/** @file repeat_each_history_amount_test.cpp
 *  @brief REPEAT-HISTORY: a RepeatEach over players may read the iteration player's turn history in a LoseLife
 *         LifeAmount$, and a Token TokenAmount$ may count the iteration player's cards.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &sub, const QString &x, const QString &players = "Player.Opponent")
{
    QMap<QString, QString> svars{{"DBA", sub}, {"X", x}};
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ " + players + " | RepeatSubAbility$ DBA"), svars);
}

} // namespace

TEST(RepeatEachHistoryAmount, LifeLostThisTurnBecomesTheTargetedPlayersHistory)
{
    const auto plan =
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$LifeLostThisTurn");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "TargetedPlayer$LifeLostThisTurn");
    EXPECT_TRUE(plan.amounts.first().count);
}

TEST(RepeatEachHistoryAmount, TokenAmountCountsTheIterationPlayersCards)
{
    const auto plan = planFor("DB$ Token | TokenAmount$ X | TokenScript$ tombspawn | TokenOwner$ Player.IsRemembered",
                              "Count$ValidGraveyard Creature.RememberedPlayerCtrl", "Player");
    ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_TRUE(plan.amounts.first().count);
    const auto chain = plan.instantiate(3, [](const QString &) { return 4; });
    EXPECT_EQ(chain.first().param("TokenAmount"), "4");
}

TEST(RepeatEachHistoryAmount, OtherPlayerCountsStayManual)
{
    EXPECT_FALSE(
        planFor("DB$ LoseLife | Defined$ Remembered | LifeAmount$ X", "PlayerCountRemembered$Bogus").isSupported());
}
