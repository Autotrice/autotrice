// t8-722: amounts read from a quantity produced earlier in the chain: a Dig that looks at as many cards as the
// counters the activation's `SubCounter<All/TYPE>` cost removed. Made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:3\nTypes:Artifact\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}

const char *kJar = "AB$ Dig | Cost$ 3 T SubCounter<All/EYEBALL> | DigNum$ X | ChangeNum$ 1 | DestinationZone$ Hand | "
                   "DestinationZone2$ Library | LibraryPosition$ -1";
} // namespace

TEST(AmountFromChain, DigNumReadsTheCountersTheCostRemoved)
{
    EXPECT_TRUE(reasonsOf(kJar, "SVar:X:SVar$CostCountersRemoved\n").isEmpty());
}

TEST(AmountFromChain, AllCountersCostIsAPartTheServerPays)
{
    const Cost cost = Cost::parse(QStringLiteral("3 T SubCounter<All/EYEBALL>"));
    ASSERT_EQ(cost.parts.size(), 1);
    EXPECT_TRUE(cost.parts[0].isCountersAll());
    EXPECT_TRUE(cost.unsupportedReasons().isEmpty() ||
                !cost.unsupportedReasons().contains(QStringLiteral("cost:SubCounter")));
    EXPECT_FALSE(Cost::parse(QStringLiteral("SubCounter<All/LOYALTY>")).parts[0].isCountersAll());
    EXPECT_FALSE(Cost::parse(QStringLiteral("SubCounter<2/EYEBALL>")).parts[0].isCountersAll());
}

TEST(AmountFromChain, TheCountIsReadOnlyWhenTheServerRecordedIt)
{
    QMap<QString, QString> svars;
    svars.insert(QStringLiteral("X"), QStringLiteral("SVar$CostCountersRemoved"));
    const CountExpr expr = CountExpr::parseAmount(QStringLiteral("X"), svars);
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesCastTimeValue());
    BoardView board;
    EXPECT_FALSE(expr.evaluate(board).has_value());
    board.costCountersRemoved = 3;
    EXPECT_EQ(expr.evaluate(board), std::optional<int>(3));
}
