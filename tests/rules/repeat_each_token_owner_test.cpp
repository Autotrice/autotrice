/** @file repeat_each_token_owner_test.cpp
 *  @brief REPEAT-TOKENOWNER: a Token inside a RepeatEach over players is owned by the iteration's player.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &owner)
{
    QMap<QString, QString> svars;
    svars.insert("DBT", "DB$ Token | TokenScript$ c_1_1_goblin | TokenOwner$ " + owner);
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBT"), svars);
}

} // namespace

TEST(RepeatEachTokenOwner, TheIterationPlayerOwnsTheTokens)
{
    for (const QString owner : {"Player.IsRemembered", "Remembered"}) {
        const auto plan = planFor(owner);
        ASSERT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
        const auto chain = plan.instantiate(3, [](const QString &) { return -1; });
        EXPECT_EQ(chain.first().param("TokenOwner"), "RepeatEachPlayer:3");
    }
}

TEST(RepeatEachTokenOwner, OtherOwnersStayAsWritten)
{
    const auto plan = planFor("You");
    ASSERT_TRUE(plan.isSupported());
    EXPECT_EQ(plan.instantiate(3, [](const QString &) { return -1; }).first().param("TokenOwner"), "You");
}
