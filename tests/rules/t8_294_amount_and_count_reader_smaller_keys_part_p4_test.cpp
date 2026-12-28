// TRAIN-T8-294-AMOUNT-AND-COUNT-READER-SMALLER-KEYS-PART-P4: Focused slice tests
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/turn_history.h>
#include <string>

using namespace rules;

namespace
{
/// Empty when every ability of the face is supported, else the reasons joined (so a failure names them).
std::string refusals(const std::string &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromStdString(text)).faces[0]);
    if (s.abilities.isEmpty()) {
        return "no abilities";
    }
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            out << a.reasons;
            if (a.reasons.isEmpty()) {
                out << QStringLiteral("unsupported");
            }
        }
    }
    return out.join(QLatin1Char(',')).toStdString();
}
} // namespace

TEST(T8294AmountAndCountReaderSmallerKeysPartP4Test, ReturnAttackingGatedByOpponentsAttacked)
{
    EXPECT_EQ("", refusals("Name:Test Phoenix\nManaCost:3 R R\nTypes:Creature Phoenix\nPT:4/2\n"
                           "A:AB$ ChangeZone | Cost$ 2 R | ActivationZone$ Graveyard | Origin$ Graveyard | "
                           "Destination$ Battlefield | Tapped$ True | Attacking$ True | "
                           "ActivationPhases$ Declare Attackers | CheckSVar$ X | SVarCompare$ GE2\n"
                           "SVar:X:PlayerCountPropertyYou$OpponentsAttackedThisCombat\n"));
}

TEST(T8294AmountAndCountReaderSmallerKeysPartP4Test, OpponentsAttackedReadsTheCountTheBoardCarries)
{
    const QMap<QString, QString> svars{
        {QStringLiteral("X"), QStringLiteral("PlayerCountPropertyYou$OpponentsAttackedThisCombat")}};
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), svars);
    ASSERT_TRUE(expr.isSupported());
    BoardView board;
    board.viewerId = 1;
    // The turn's history spans every combat, so it is never what "this combat" reads.
    auto history = std::make_shared<TurnHistory>();
    history->attackedOpponentsByPlayer[1][2].insert({quintptr(7), 0});
    history->attackedOpponentsByPlayer[1][3].insert({quintptr(8), 0});
    board.turnHistory = history;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.triggerOpponentsAttackedCount = 1;
    EXPECT_EQ(1, expr.evaluate(board).value_or(-1));
    board.triggerOpponentsAttackedCount = 2;
    EXPECT_EQ(2, expr.evaluate(board).value_or(-1));
}

TEST(T8294AmountAndCountReaderSmallerKeysPartP4Test, OpponentsAttackedStillTriggerOnlyOnLinks)
{
    EXPECT_NE("", refusals("Name:T\nManaCost:3\nTypes:Creature Bear\nPT:1/1\n"
                           "A:AB$ ChangeZone | Cost$ 2 | Origin$ Graveyard | Destination$ Battlefield | "
                           "ActivationZone$ Graveyard | SubAbility$ D\n"
                           "SVar:D:DB$ Draw | NumCards$ X\n"
                           "SVar:X:PlayerCountPropertyYou$OpponentsAttackedThisCombat\n"));
}
