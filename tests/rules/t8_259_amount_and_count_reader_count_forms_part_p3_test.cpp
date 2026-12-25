// TRAIN-T8-259-AMOUNT-AND-COUNT-READER-COUNT-FORMS-PART-P3: Focused slice tests
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>

using namespace rules;

TEST(T8259CountFormsP3, TriggeredCardTimesKickedReadsTheTriggeringSpell)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredCard$TimesKicked", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggeredSpellKicked = 2;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T8259CountFormsP3, ControllerOpponentsAttackedReadsThatPlayersHistory)
{
    const CountExpr expr = CountExpr::parseAmount("TriggeredCardController$OpponentsAttackedThisTurn", {});
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    BoardView::TriggeredPlayerView view;
    view.id = 3;
    board.triggeredCardController = view;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no history
    auto history = std::make_shared<TurnHistory>();
    board.turnHistory = history;
    EXPECT_EQ(expr.evaluate(board), 0);
    history->attackedOpponentsByPlayer[3][1].insert({1, 0});
    history->attackedOpponentsByPlayer[3][2].insert({2, 0});
    history->attackedOpponentsByPlayer[3][3].insert({3, 0}); // itself never counts
    EXPECT_EQ(expr.evaluate(board), 2);
}
