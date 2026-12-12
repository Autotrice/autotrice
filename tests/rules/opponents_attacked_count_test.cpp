// PlayerCountPropertyYou$OpponentsAttackedThisCombat: the distinct players (or planeswalker controllers) an
// AttackersDeclared trigger's controller attacked in its declaration.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CountExpr;
using rules::TriggerScope;
using rules::TriggerSpec;

TEST(OpponentsAttackedCount, ParsesAndEvaluates)
{
    const CountExpr expr = CountExpr::parseAmount("Y", {{"Y", "PlayerCountPropertyYou$OpponentsAttackedThisCombat"}});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggerOpponentsAttackedCount());
    EXPECT_FALSE(expr.usesTriggerAttackerCount());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggerOpponentsAttackedCount = 2;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(OpponentsAttackedCount, ScopeIsAttackersDeclaredOnly)
{
    const TriggerScope attacked = rules::triggerScopeFor(TriggerSpec::Event::AttackersDeclared);
    EXPECT_TRUE(attacked.hasOpponentsAttackedCount);
    const TriggerScope entered = rules::triggerScopeFor(TriggerSpec::Event::Entered);
    EXPECT_FALSE(entered.hasOpponentsAttackedCount);
}
