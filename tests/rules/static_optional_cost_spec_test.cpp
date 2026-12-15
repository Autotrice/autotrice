// STATIC-OPTIONAL-COST: the Defiler cycle's `Mode$ OptionalCost | Cost$ PayLife<N> | ReduceColor$ <colour>` static is
// vouched for (the server keeps auto-pay off for the spells it covers); other additional-cost shapes stay manual.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nS:") + QString::fromLatin1(staticLine) +
                         QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

bool optionalCostRefused(const char *staticLine)
{
    return reasonsOf(staticLine).contains(QStringLiteral("static:OptionalCost"));
}
} // namespace

TEST(StaticOptionalCostSpecTest, DefilerShapeIsSupported)
{
    for (const char *colour : {"W", "U", "B", "R", "G"}) {
        const QByteArray line =
            QByteArray("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ "
                       "You | Cost$ PayLife<2> | ReduceColor$ ") +
            colour + " | Description$ x";
        EXPECT_TRUE(reasonsOf(line.constData()).isEmpty()) << colour;
    }
}

TEST(StaticOptionalCostSpecTest, OtherAdditionalCostsStayManual)
{
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                    "Cost$ Blight<1> | Description$ x"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | EffectZone$ All | ValidCard$ Card.Self | ValidSA$ Spell | "
                                    "Cost$ 2 R | Description$ x"));
}

TEST(StaticOptionalCostSpecTest, DefilerVariationsStayManual)
{
    // No ReduceColor, a non-colour, other activators / spell kinds, another zone and an unknown param are refused.
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2>"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ X"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ Opponent "
                            "| Cost$ PayLife<2> | ReduceColor$ G"));
    EXPECT_TRUE(optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Activated | Activator$ "
                                    "You | Cost$ PayLife<2> | ReduceColor$ G"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ G | EffectZone$ Graveyard"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<2> | ReduceColor$ G | Bogus$ 1"));
    EXPECT_TRUE(
        optionalCostRefused("Mode$ OptionalCost | ValidCard$ Permanent.Green | ValidSA$ Spell | Activator$ You | "
                            "Cost$ PayLife<X> | ReduceColor$ G"));
}
