// t8-704-repl-draw: Reed Richards, Smartest Man's draw replacement ("the first time you would draw a card each turn
// except the first card you draw during each of your draw steps, you draw four cards instead") is read as an applied
// draw-amount line. Real card line quoted; the other scripts are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &body)
{
    const CardFace card = CardScript::parse(QStringLiteral("Name:T\nManaCost:1\nTypes:Creature\nPT:1/1\nR:") + line +
                                            QStringLiteral("\nSVar:Body:") + body + QLatin1Char('\n'))
                              .faces[0];
    return ReplacementSpec::parse(card, card.replacements[0]);
}
} // namespace

TEST(T8704ReplDraw, FirstExtraDrawIsAnAppliedDrawAmountLine)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral(
                      "Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | FirstExtraCardDrawnThisTurn$ True | "
                      "ReplaceWith$ Body | Description$ x"),
                  QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 4"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DrawAmountLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_TRUE(spec.drawAmount().firstExtra);
    EXPECT_FALSE(spec.drawAmount().notFirstInDrawStep);
    EXPECT_EQ(spec.drawAmount().numCards, 4);
}

TEST(T8704ReplDraw, FirstExtraValueMustBeTrueAndExcludesTheDrawStepKey)
{
    EXPECT_NE(parseLine(QStringLiteral("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                       "FirstExtraCardDrawnThisTurn$ False | ReplaceWith$ Body"),
                        QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 4"))
                  .kind,
              ReplacementSpec::DrawAmountLine);
    EXPECT_NE(parseLine(QStringLiteral("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | "
                                       "FirstExtraCardDrawnThisTurn$ True | NotFirstCardInDrawStep$ True | "
                                       "ReplaceWith$ Body"),
                        QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 4"))
                  .kind,
              ReplacementSpec::DrawAmountLine);
}

TEST(T8704ReplDraw, OpponentScopedFirstExtraStaysManual)
{
    EXPECT_NE(parseLine(QStringLiteral("Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ Opponent | "
                                       "FirstExtraCardDrawnThisTurn$ True | ReplaceWith$ Body"),
                        QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 4"))
                  .kind,
              ReplacementSpec::DrawAmountLine);
}
