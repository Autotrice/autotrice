// Phase triggers gated on `CheckSVar$ X` with `X = Count$MaxCombatDamageThisTurn`: the most combat damage any one
// player was dealt this turn. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{

QString phaseCard(const QString &gate)
{
    return QStringLiteral(
               "Name:Test\nManaCost:2\nTypes:Enchantment\n"
               "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | TriggerZones$ Battlefield | %1 | "
               "Execute$ Trig\nSVar:Trig:DB$ GainLife | LifeAmount$ 1\nSVar:X:Count$MaxCombatDamageThisTurn\n")
        .arg(gate);
}

bool triggerSupported(const QString &gate)
{
    const FaceSupport s = checkSupport(CardScript::parse(phaseCard(gate)).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

BoardView boardWith(const std::shared_ptr<TurnHistory> &history)
{
    BoardView board;
    board.viewerId = 0;
    board.opponentIds = {1, 2};
    board.turnHistory = history;
    return board;
}

} // namespace

TEST(TriggerPhaseChecksvarSpecTest, MaxCombatDamageGateIsSupported)
{
    EXPECT_TRUE(triggerSupported(QStringLiteral("CheckSVar$ X | SVarCompare$ GE6")));
    EXPECT_TRUE(triggerSupported(QStringLiteral("CheckSVar$ Count$MaxCombatDamageThisTurn | SVarCompare$ GE6")));
}

TEST(TriggerPhaseChecksvarSpecTest, UnreadCountsStayManual)
{
    // A neighbouring history count the evaluator does not read keeps the trigger manual.
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$MaxCombatDamageThisTurn Card.Self"), {}).isSupported());
    EXPECT_FALSE(CountExpr::parseAmount(QStringLiteral("Count$MaxCombatDamageNextTurn"), {}).isSupported());
}

TEST(TriggerPhaseChecksvarSpecTest, MaxCombatDamageIsTheMostOnePlayerTook)
{
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("Count$MaxCombatDamageThisTurn"), {});
    ASSERT_TRUE(expr.isSupported());
    BoardView none;
    EXPECT_EQ(expr.evaluate(none), std::nullopt) << "no history: unknown, not zero";

    auto history = std::make_shared<TurnHistory>();
    EXPECT_EQ(expr.evaluate(boardWith(history)), 0);
    history->damageTaken[1] = 9;
    history->combatDamageTaken[1] = 2;
    history->combatDamageTaken[2] = 4;
    history->damageTaken[2] = 4;
    EXPECT_EQ(expr.evaluate(boardWith(history)), 4) << "per player, not the total, and combat only";
    history->damageTaken[0] = 7;
    history->combatDamageTaken[0] = 7;
    EXPECT_EQ(expr.evaluate(boardWith(history)), 7) << "your own damage counts";
}
