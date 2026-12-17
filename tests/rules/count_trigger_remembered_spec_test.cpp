// CountExpr: TriggerRemembered, RememberedNumber and TriggeredTarget counts.
// Pins the forms that already read recorded values and checks the rest stay refused with a reason.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using rules::BoardView;
using rules::CountExpr;

namespace
{
CountExpr parse(const char *text)
{
    return CountExpr::parseAmount(QString::fromLatin1(text), {});
}
} // namespace

TEST(CountTriggerRememberedSpecTest, RememberedNumberReadsOnlyARecordedNumber)
{
    const CountExpr expr = parse("Count$RememberedNumber");
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // never guessed from the remembered cards
    board.remembered = QList<rules::CardFacts>{rules::CardFacts{}, rules::CardFacts{}};
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.rememberedAmount = 4;
    EXPECT_EQ(expr.evaluate(board), 4);
}

TEST(CountTriggerRememberedSpecTest, TriggerRememberAmountAlreadyReadsTheCarriedNumber)
{
    const CountExpr expr = parse("Count$TriggerRememberAmount");
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.rememberedAmount = 2;
    EXPECT_EQ(expr.evaluate(board), 2);
}

TEST(CountTriggerRememberedSpecTest, TriggerRememberedCardManaCostReadsTheCarriedValue)
{
    const CountExpr expr = parse("TriggerRemembered$CardManaCost");
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesTriggerRememberedCmc());
    BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.triggerRememberedCmc = 3;
    EXPECT_EQ(expr.evaluate(board), 3);
}

TEST(CountTriggerRememberedSpecTest, TriggeredTargetLifeAndHandReadTheDamagedPlayer)
{
    const CountExpr life = parse("TriggeredTarget$LifeTotal");
    const CountExpr hand = parse("TriggeredTarget$CardsInHand");
    ASSERT_TRUE(life.isSupported() && hand.isSupported());
    EXPECT_TRUE(life.usesTriggeredTargetPlayer());
    EXPECT_TRUE(life.usesTriggeredPlayer()); // excluded wherever no trigger event is in scope
    EXPECT_FALSE(life.usesTriggeredPlayerNamed());
    BoardView board;
    EXPECT_EQ(life.evaluate(board), std::nullopt); // damage went to a permanent: stays manual
    EXPECT_EQ(hand.evaluate(board), std::nullopt);
    board.triggeredTargetLife = 17;
    board.triggeredTargetHand = 5;
    EXPECT_EQ(life.evaluate(board), 17);
    EXPECT_EQ(hand.evaluate(board), 5);
    // The player the phase is about is a different value.
    board.triggeredPlayerLife = 3;
    EXPECT_EQ(life.evaluate(board), 17);
}

TEST(CountTriggerRememberedSpecTest, TriggeredTargetHalfUpRoundsTheLifeTotal)
{
    const CountExpr expr = parse("SVar$X");
    (void)expr;
    const CountExpr half =
        CountExpr::parseAmount(QStringLiteral("X"), {{"X", QStringLiteral("TriggeredTarget$LifeTotal/HalfUp")}});
    ASSERT_TRUE(half.isSupported());
    BoardView board;
    board.triggeredTargetLife = 7;
    EXPECT_EQ(half.evaluate(board), 4);
}

TEST(CountTriggerRememberedSpecTest, UnsupportedTriggeredTargetPropertiesStayRefused)
{
    EXPECT_FALSE(parse("TriggeredTarget$Counters.Poison").isSupported());
    EXPECT_FALSE(parse("TriggeredTarget$LifeLostThisTurn").isSupported());
}

namespace
{
rules::CardFacts creatureFacts(int power, int toughness)
{
    rules::CardFacts card;
    card.powerKnown = true;
    card.power = power;
    card.toughness = toughness;
    return card;
}
} // namespace

TEST(CountTriggerRememberedSpecTest, CarriedCardsSumPowerToughnessAndCount)
{
    const CountExpr power = parse("TriggerRemembered$CardPower");
    const CountExpr toughness = parse("TriggerRemembered$CardToughness");
    const CountExpr amount = parse("TriggerRemembered$Amount");
    ASSERT_TRUE(power.isSupported() && toughness.isSupported() && amount.isSupported());
    EXPECT_TRUE(power.usesTriggerRememberedCmc()); // excluded wherever no reflexive trigger is in scope
    BoardView board;
    EXPECT_EQ(power.evaluate(board), std::nullopt); // no reflexive trigger: stays manual
    EXPECT_EQ(amount.evaluate(board), std::nullopt);
    board.remembered = QList<rules::CardFacts>{creatureFacts(9, 9)}; // the chain's own memory is a different list
    EXPECT_EQ(power.evaluate(board), std::nullopt);
    board.triggerRememberedCards = QList<rules::CardFacts>{creatureFacts(2, 3), creatureFacts(4, 1)};
    EXPECT_EQ(power.evaluate(board), 6);
    EXPECT_EQ(toughness.evaluate(board), 4);
    EXPECT_EQ(amount.evaluate(board), 2);
}

TEST(CountTriggerRememberedSpecTest, CarriedCardWithUnknownPowerStaysManual)
{
    const CountExpr power = parse("TriggerRemembered$CardPower");
    BoardView board;
    board.triggerRememberedCards = QList<rules::CardFacts>{rules::CardFacts{}};
    EXPECT_EQ(power.evaluate(board), std::nullopt);
}
