// T8-179: `XMin<N>` in an activated cost (X can't be zero) and an X-count `ExileFromGrave<X/..>` part.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\nPT:1/1\nA:") + ability +
                         QStringLiteral("\nSVar:X:Count$xPaid\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : support.abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(CostXMin, TokenIsParsedAsXBound)
{
    const Cost cost = Cost::parse(QStringLiteral("XMin1 X U"));
    EXPECT_EQ(cost.xMin, 1);
    EXPECT_EQ(cost.mana.xCount(), 1);
}

TEST(CostXMin, LudevicShapeReportsNoCostUnknown)
{
    const QStringList reasons = reasonsOf(QStringLiteral("AB$ SetState | Cost$ XMin1 X U U B B "
                                                         "ExileFromGrave<X/Creature/creature cards> | Defined$ Self "
                                                         "| Mode$ Transform | SorcerySpeed$ True"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("cost:unknown"))) << reasons.join(',').toStdString();
    EXPECT_EQ(reasons, QStringList{}) << reasons.join(',').toStdString();
}

TEST(CostXMin, UnreadableTokenOrMissingXStillRefused)
{
    // A made-up word is still unknown, and XMin without an X in the cost has no X to bound.
    EXPECT_TRUE(reasonsOf(QStringLiteral("AB$ SetState | Cost$ XMin1 X U Bogus | Defined$ Self | Mode$ Transform"))
                    .contains(QStringLiteral("cost:unknown")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("AB$ SetState | Cost$ XMin1 U | Defined$ Self | Mode$ Transform"))
                    .contains(QStringLiteral("cost:unknown")));
}
