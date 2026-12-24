/** @file fix_2249_repeateach_scoped_link_test.cpp
 *  @brief #2249: a RepeatEach over players exempts a count of the iteration player's board from the pass's own writes
 *         only when the writing link is at or after the counting link, since the count is read before the pass runs.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

const QString kLose = QStringLiteral("DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ X");
const QString kRepeat = QStringLiteral("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA");
const QString kToken = QStringLiteral("DB$ Token | TokenOwner$ Remembered | TokenAmount$ X | TokenScript$ c_1_1_g_cat");
const QString kCreatures = QStringLiteral("Count$Valid Creature.RememberedPlayerCtrl");

rules::RepeatEachPlan planFor(const QString &sub, const QString &x, QMap<QString, QString> more = {})
{
    more.insert("DBA", sub);
    more.insert("X", x);
    return rules::RepeatEachPlan::parse(rules::ScriptAbility::parse(kRepeat), more);
}

QString reasonsOf(const rules::RepeatEachPlan &plan)
{
    return plan.reasons.join(",");
}

} // namespace

TEST(Fix2249RepeatEachScopedLink, ASacrificeBeforeTheCountIsNotExempt)
{
    // The issue's scenario: the pass's count is read before any of its links run, so the sacrifice ahead of the
    // Token's count leaves it stale even though the sacrifice acts on the iteration player.
    const QString sacrifice = "DB$ Sacrifice | Defined$ Remembered | SacValid$ Creature | Amount$ 1";
    const auto plan = planFor(sacrifice + " | SubAbility$ DBToken", kCreatures, {{"DBToken", kToken}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:Token.TokenAmount.after-iteration")) << reasonsOf(plan).toStdString();
}

TEST(Fix2249RepeatEachScopedLink, AScopedWriteAfterTheCountStaysExempt)
{
    // The count was read for this pass already: more tokens for the same player after its own link change nothing it
    // reads.
    const QString more = "DB$ Token | TokenOwner$ Remembered | TokenAmount$ 1 | TokenScript$ c_1_1_g_cat";
    const auto plan = planFor(kToken + " | SubAbility$ DBMore", kCreatures, {{"DBMore", more}});
    ASSERT_TRUE(plan.isSupported()) << reasonsOf(plan).toStdString();
    ASSERT_EQ(plan.amounts.size(), 1);
    EXPECT_EQ(plan.amounts.first().stat, "Count$Valid Creature.TargetedPlayerCtrl");
}

TEST(Fix2249RepeatEachScopedLink, ASacrificeAfterTheCountIsNotExempt)
{
    // #2451: the resolver plans no Sacrifice after a link that changed the board (prompt:after-token here, and the
    // next pass's Sacrifice after this one), so a Sacrifice never keeps the exemption.
    const QString sacrifice = "DB$ Sacrifice | Defined$ Remembered | SacValid$ Creature | Amount$ 1";
    const auto plan = planFor(kToken + " | SubAbility$ DBSac", kCreatures, {{"DBSac", sacrifice}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains("repeat:Token.TokenAmount.after-iteration")) << reasonsOf(plan).toStdString();
}

TEST(Fix2249RepeatEachScopedLink, ACountThatDoesNotReadTheIterationPlayersBoardIsNotExempt)
{
    // The scoped exemption never applied to a count that does not read the iteration player's board (here the
    // graveyard rewrite): a conflicting link refuses it on either side of the count.
    const QString graves = "Count$ValidGraveyard Card.RememberedPlayerCtrl";
    const QString sacrifice = "DB$ Sacrifice | Defined$ Remembered | SacValid$ Card | Amount$ 1";
    EXPECT_FALSE(planFor(sacrifice + " | SubAbility$ DBB", graves, {{"DBB", kLose}}).isSupported());
    EXPECT_FALSE(planFor(kLose + " | SubAbility$ DBB", graves, {{"DBB", sacrifice}}).isSupported());
}
