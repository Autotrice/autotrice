// W11-TOKEN-EXPR-AND-PUMP: Token PumpKeywords/PumpDuration and more computed TokenAmount shapes.
#include <gtest/gtest.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/token_effect.h>

using rules::CountExpr;
using rules::ScriptAbility;
using rules::TokenEffect;

namespace
{
TokenEffect token(const QString &params, const QMap<QString, QString> &svars = {})
{
    return TokenEffect::parse(ScriptAbility::parse("DB$ Token | TokenScript$ r_1_1_goblin | " + params), &svars);
}
} // namespace

TEST(TokenExprPump, KeywordsAndDurations)
{
    const TokenEffect eot = token("PumpKeywords$ Menace & Haste | PumpDuration$ EOT");
    EXPECT_TRUE(eot.unsupported.isEmpty());
    EXPECT_EQ(eot.pumpKeywords, QStringList({"Menace", "Haste"}));
    EXPECT_TRUE(eot.pumpUntilEndOfTurn);
    EXPECT_FALSE(token("PumpKeywords$ Haste").pumpUntilEndOfTurn);
    // PumpKeywords Banding is supported since L7 (#1553).
    EXPECT_TRUE(token("PumpKeywords$ Banding").unsupported.isEmpty());
    EXPECT_FALSE(token("PumpKeywords$ HIDDEN CARDNAME can't block.").unsupported.isEmpty());
    EXPECT_FALSE(token("PumpDuration$ EOT").unsupported.isEmpty());
    EXPECT_FALSE(token("PumpKeywords$ Haste | PumpDuration$ UntilYourNextTurn").unsupported.isEmpty());
}

TEST(TokenExprPump, NewAmountShapes)
{
    const QMap<QString, QString> svars = {{"A", "Count$FatefulHour.5.2"},
                                          {"B", "Count$Chroma.White"},
                                          {"C", "PlayerCountOpponents$HasPropertywithMoreCreaturesThanYou"},
                                          {"D", "PlayerCountOpponents$HasPropertywithMoreLandsThanYou"},
                                          {"E", "Targeted$CardPower"}};
    for (const char *name : {"A", "B", "C", "D", "E"}) {
        EXPECT_TRUE(token(QStringLiteral("TokenAmount$ %1").arg(name), svars).unsupported.isEmpty()) << name;
    }
    rules::BoardView board;
    board.yourLife = 5;
    EXPECT_EQ(CountExpr::parseAmount("A", svars).evaluate(board), 5);
    board.yourLife = 6;
    EXPECT_EQ(CountExpr::parseAmount("A", svars).evaluate(board), 2);
}
