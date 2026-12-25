/** @file t8_513_loops_that_change_a_different_player_each_spec_test.cpp
 *  @brief T8-513: a RepeatEach over players with a Sacrifice whose Amount$ counts the iteration player's own cards
 *         is supported; one that counts something else stays refused.
 *  @ingroup Tests
 */

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/repeat_each.h>

namespace
{

rules::RepeatEachPlan planFor(const QString &body, const QMap<QString, QString> &extra = {})
{
    QMap<QString, QString> svars{{"DBA", body}};
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) {
        svars.insert(it.key(), it.value());
    }
    return rules::RepeatEachPlan::parse(
        rules::ScriptAbility::parse("DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBA"), svars);
}

} // namespace

// Fraying Omnipotence / Pox Plague / Legate Lanius / Zodiark: the sacrifice share is a count of the pass player's
// own creatures. The passes act on different players, so the count is not disturbed by the loop.
TEST(RepeatEachSacrifice, AnIterationScopedSacrificeAmountIsSupported)
{
    const auto plan = planFor("DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered",
                              {{"E", "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp"}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}

// The same count on a Sacrifice that acts on someone other than the iteration player is still refused: the pass
// player's cards are not what it sacrifices.
TEST(RepeatEachSacrifice, ASacrificeThatActsOnAnotherPlayerStaysRefused)
{
    const auto plan = planFor("DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ You",
                              {{"E", "PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp"}});
    EXPECT_FALSE(plan.isSupported());
    EXPECT_TRUE(plan.reasons.contains(QStringLiteral("repeat:Sacrifice.Amount.after-iteration")))
        << plan.reasons.join(",").toStdString();
}

// The discard half of the same loop (Fraying: half the hand) is read per pass too.
TEST(RepeatEachSacrifice, AnIterationScopedDiscardAmountIsSupported)
{
    const auto plan = planFor("DB$ Discard | Mode$ TgtChoose | NumCards$ C | Defined$ Player.IsRemembered",
                              {{"C", "PlayerCountRemembered$CardsInHand/HalfUp"}});
    EXPECT_TRUE(plan.isSupported()) << plan.reasons.join(",").toStdString();
}
