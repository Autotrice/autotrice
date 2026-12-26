/** @file repeat_each_pass_remembers_players_test.cpp
 *  @brief t8-978: a noted-player pass that remembers the caster (`Bookkeeping | RememberObjects$ You`) plans only
 *         for the noted splice and only for the Token owner / Draw target reads; other forms stay refused.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &head, const QString &note, const QString &body)
{
    const QMap<QString, QString> svars{{"DBNote", note}, {"DBBody", body}};
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), svars);
}

const QString kNote = QStringLiteral("DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBBody");
const QString kNotedHead = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ "
                                          "DBNote | ClearRememberedBeforeLoop$ True");
const QString kPlainHead = QStringLiteral(
    "SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBNote | ClearRememberedBeforeLoop$ True");

} // namespace

TEST(RepeatEachPassRemembersPlayers, MasterOfCeremoniesChainPlans)
{
    EXPECT_TRUE(
        planFor(kNotedHead, kNote, "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac").isSupported());
    EXPECT_TRUE(planFor(kNotedHead, kNote, "DB$ Draw | Defined$ Remembered").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, OtherRememberedPlayerReadsStayRefused)
{
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ LoseLife | Defined$ Remembered | LifeAmount$ 1").isSupported());
    EXPECT_FALSE(planFor(kNotedHead, kNote, "DB$ GainLife | Defined$ Remembered | LifeAmount$ 1").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, ANonNotedPassThatRemembersTheCasterStaysRefused)
{
    EXPECT_FALSE(
        planFor(kPlainHead, kNote, "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac").isSupported());
    EXPECT_FALSE(planFor(kPlainHead, kNote, "DB$ Draw | Defined$ Remembered").isSupported());
}

TEST(RepeatEachPassRemembersPlayers, AnSVarAmountReadingRememberedStaysRefused)
{
    const QMap<QString, QString> svars{{"DBNote", kNote},
                                       {"DBBody", "DB$ Draw | Defined$ Remembered | NumCards$ X"},
                                       {"X", "Count$Valid Creature.RememberedPlayerCtrl"}};
    EXPECT_FALSE(rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kNotedHead), svars).isSupported());
}

TEST(RepeatEachPassRemembersPlayers, CoverageNoLongerListsMasterOfCeremonies)
{
    const QMap<QString, QString> svars{
        {"DBMoney", "DB$ RepeatEach | RepeatPlayers$ Player.NotedForMoney | RepeatSubAbility$ DBMoneyNote | "
                    "SubAbility$ DBSecrets | ClearRememberedBeforeLoop$ True"},
        {"DBMoneyNote", "DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBTreasure"},
        {"DBTreasure", "DB$ Token | TokenOwner$ Remembered | TokenScript$ c_a_treasure_sac"},
        {"DBSecrets", "DB$ RepeatEach | RepeatPlayers$ Player.NotedForSecrets | RepeatSubAbility$ DBSecretsNote | "
                      "ClearRememberedBeforeLoop$ True"},
        {"DBSecretsNote", "DB$ Bookkeeping | RememberObjects$ You | SubAbility$ DBDraw"},
        {"DBDraw", "DB$ Draw | Defined$ Remembered"}};
    for (const QString &head : {svars.value("DBMoney"), svars.value("DBSecrets")}) {
        const rules::RepeatEachPlan plan = rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(head), svars);
        EXPECT_TRUE(plan.isSupported());
    }
}
