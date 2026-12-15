// CountExpr: TriggerRemembered, RememberedNumber and TriggeredTarget counts.
// Pins the forms that already read recorded values and checks the rest stay refused with a reason.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>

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

TEST(CountTriggerRememberedSpecTest, TriggerRememberedOtherFormsStayRefused)
{
    for (const char *text : {"TriggerRemembered$Amount", "TriggerRemembered$CardPower", "Count$TriggerRememberAmount",
                             "TriggeredTarget$CardPower", "Count$TriggeredTarget"}) {
        const CountExpr expr = parse(text);
        EXPECT_FALSE(expr.isSupported()) << text;
        EXPECT_FALSE(expr.unsupported.isEmpty()) << text;
    }
}
