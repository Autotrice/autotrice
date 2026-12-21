// t6u-count-expr-b: ValidHand counts whose hand the server names by a player form
// (ChosenCtrl, RememberedPlayerCtrl, EnchantedController, TriggeredAttackingPlayer).
// Card scripts are made-up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

using rules::BoardView;
using rules::CardFacts;
using rules::CountExpr;
using rules::PlayerStats;

namespace
{

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

BoardView boardWithHands()
{
    BoardView board;
    PlayerStats you;
    you.you = true;
    you.id = 1;
    you.hand = 3;
    PlayerStats second;
    second.id = 2;
    second.hand = 5;
    PlayerStats third;
    third.id = 3;
    third.hand = 2;
    board.playerStats = {you, second, third};
    board.viewerId = 1;
    board.yourHandSize = 3;
    return board;
}

} // namespace

TEST(T6uCountExprB, NamedHandSelectorsParse)
{
    for (const char *text : {"Count$ValidHand Card.ChosenCtrl", "Count$ValidHand Card.ChosenCtrl/Minus.4",
                             "Count$ValidHand Card.RememberedPlayerCtrl",
                             "Count$ValidHand Card.OwnedBy EnchantedController",
                             "Count$ValidHand Card.OwnedBy TriggeredAttackingPlayer"}) {
        const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
        EXPECT_TRUE(expr.isSupported()) << text << ": " << joined(expr.unsupported).toStdString();
    }
}

// A selector that filters the hidden cards of a hand stays manual: only the size of another
// player's hand is public.
TEST(T6uCountExprB, FilteredHandSelectorsStayManual)
{
    for (const char *text : {"Count$ValidHand Mountain.TargetedPlayerCtrl,Card.TargetedPlayerCtrl+Red",
                             "Count$ValidHand Creature.Legendary+IsRemembered",
                             "Count$ValidHand Artifact.RememberedPlayerCtrl",
                             "Count$ValidHand Card.IsRemembered", "Count$ValidHand Card.NamedCard",
                             "Count$ValidHand Creature.OwnedBy TargetedController"}) {
        const CountExpr expr = CountExpr::parseAmount(QString::fromLatin1(text), {});
        EXPECT_FALSE(expr.isSupported()) << text;
        EXPECT_TRUE(expr.unsupported.contains(QStringLiteral("count:ValidHand")))
            << text << ": " << joined(expr.unsupported).toStdString();
    }
}

TEST(T6uCountExprB, ChosenPlayerHandSize)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.ChosenCtrl", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board = boardWithHands();
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no chosen player: stays manual
    board.chosenPlayerId = 2;
    EXPECT_EQ(expr.evaluate(board), 5);
    board.chosenPlayerId = 1; // the caster counts too
    EXPECT_EQ(expr.evaluate(board), 3);
    board.chosenPlayerId = 9; // the server did not name that player's numbers
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST(T6uCountExprB, ChosenPlayerHandWithMath)
{
    const QMap<QString, QString> svars = {{"Y", "Count$ValidHand Card.YouOwn"}};
    const CountExpr minusFour = CountExpr::parseAmount("Count$ValidHand Card.ChosenCtrl/Minus.4", {});
    const CountExpr minusY = CountExpr::parseAmount("Count$ValidHand Card.ChosenCtrl/Minus.Y", svars);
    ASSERT_TRUE(minusFour.isSupported()) << joined(minusFour.unsupported).toStdString();
    ASSERT_TRUE(minusY.isSupported()) << joined(minusY.unsupported).toStdString();
    BoardView board = boardWithHands();
    board.chosenPlayerId = 2;
    EXPECT_EQ(minusFour.evaluate(board), 1);
    EXPECT_EQ(minusY.evaluate(board), 2);
}

TEST(T6uCountExprB, RememberedPlayersHandSizes)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.RememberedPlayerCtrl", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board = boardWithHands();
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no remembered players: stays manual
    board.rememberedPlayerIds = QList<int>{2};
    EXPECT_EQ(expr.evaluate(board), 5);
    board.rememberedPlayerIds = QList<int>{1, 3};
    EXPECT_EQ(expr.evaluate(board), 5);
    board.rememberedPlayerIds = QList<int>{9};
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST(T6uCountExprB, EnchantedControllerHandSize)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.OwnedBy EnchantedController", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board = boardWithHands();
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no host: stays manual
    CardFacts host;
    host.controllerId = 3;
    board.attachedHostCard = host;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(T6uCountExprB, TriggeredAttackingPlayerHandSize)
{
    const CountExpr expr = CountExpr::parseAmount("Count$ValidHand Card.OwnedBy TriggeredAttackingPlayer", {});
    ASSERT_TRUE(expr.isSupported()) << joined(expr.unsupported).toStdString();
    BoardView board = boardWithHands();
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no attack trigger: stays manual
    CardFacts attacker;
    attacker.controllerId = 2;
    board.triggeredAttacker = attacker;
    EXPECT_EQ(expr.evaluate(board), 5);
}
