#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/cost_modifier.h>

using namespace rules;

namespace
{
CostModifier fromLine(const char *line)
{
    return CostModifier::fromAbilityParam(ScriptAbility::parse(QString::fromLatin1(line)), {});
}
} // namespace

TEST(AbilityReduceCostInline, InlineCountIsReadable)
{
    const CostModifier m = fromLine("AB$ Mill | Cost$ 3 B | ReduceCost$ Count$Valid Creature.Legendary+YouCtrl | NumCards$ 3");
    EXPECT_TRUE(m.isSupported());
    EXPECT_TRUE(m.counted);
}

TEST(AbilityReduceCostInline, PlainIntegerStillWorks)
{
    const CostModifier m = fromLine("AB$ Mill | Cost$ 3 B | ReduceCost$ 2 | NumCards$ 3");
    EXPECT_TRUE(m.isSupported());
    EXPECT_EQ(m.amount, 2);
}

TEST(AbilityReduceCostInline, UnknownNameStaysManual)
{
    const CostModifier m = fromLine("AB$ Mill | Cost$ 3 B | ReduceCost$ Mystery | NumCards$ 3");
    EXPECT_FALSE(m.isSupported());
}
