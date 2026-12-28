// Mana abilities with AddCounter<N/LOYALTY>, Mill<N> and PayEnergy<N> costs.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const char *line)
{
    return CardScript::parse(QStringLiteral("Name:Test\nTypes:Land\nA:AB$ Mana | ") + QString::fromLatin1(line) +
                             QLatin1Char('\n'))
        .faces[0];
}

bool automated(const char *line)
{
    return manaAbilityReasons(faceOf(line), 0).isEmpty();
}
} // namespace

TEST(ManaCostLoyaltyMillSpecTest, FixedLoyaltyMillAndEnergyCostsAreAutomated)
{
    EXPECT_TRUE(automated("Cost$ AddCounter<1/LOYALTY> | Planeswalker$ True | Produced$ G"));
    EXPECT_TRUE(automated("Cost$ AddCounter<2/LOYALTY> | Produced$ G"));
    EXPECT_TRUE(automated("Cost$ T Mill<2> | Produced$ U"));
    EXPECT_TRUE(automated("Cost$ T PayEnergy<1> | Produced$ R"));
    EXPECT_TRUE(automated("Cost$ SubCounter<1/LOYALTY> | Planeswalker$ True | Produced$ R"));
}

TEST(ManaCostLoyaltyMillSpecTest, VariableOtherCounterAndCombinedCostsStayManual)
{
    EXPECT_FALSE(automated("Cost$ T Mill<X> | Produced$ U"));
    EXPECT_FALSE(automated("Cost$ T PayEnergy<X> | Produced$ R"));
    EXPECT_TRUE(automated("Cost$ AddCounter<1/CHARGE> | Produced$ G"));
    EXPECT_FALSE(automated("Cost$ AddCounter<X/LOYALTY> | Produced$ G"));
    EXPECT_FALSE(automated("Cost$ SubCounter<X/LOYALTY> | Produced$ G"));
    EXPECT_FALSE(automated("Cost$ T Mill<1> Sac<1/CARDNAME> | Produced$ U"));
    EXPECT_FALSE(automated("Cost$ AddCounter<1/LOYALTY> SubCounter<1/CHARGE> | Produced$ G"));
}

// CR 605.1a / 606.1: a loyalty cost on the source makes a loyalty ability, never a mana ability.
TEST(ManaCostLoyaltyMillSpecTest, ALoyaltyCostLineIsNotAManaAbility)
{
    for (const char *line : {"Cost$ AddCounter<2/LOYALTY> | Produced$ G", "Cost$ SubCounter<0/LOYALTY> | Produced$ G",
                             "Cost$ SubCounter<1/LOYALTY/NICKNAME> | Produced$ G"}) {
        EXPECT_TRUE(manaAbilities(faceOf(line)).isEmpty()) << line;
    }
    EXPECT_FALSE(manaAbilities(faceOf("Cost$ AddCounter<1/CHARGE> | Produced$ G")).isEmpty());
}
