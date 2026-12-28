/** @file t8_245_amount_and_count_reader_smaller_keys_part_p5_test.cpp
 *  @brief T8-245 (part 5): `CounterNum$` on a Pump link is a vestigial Forge AI hint (Arwen, Mortal Queen puts her
 *         counters through a PutCounter sub-link), so the Pump reader ignores it instead of refusing the card.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

TEST(T8245PumpCounterNum, PumpIgnoresCounterNumHint)
{
    const QStringList reasons = rules::checkAbilityLink(rules::ScriptAbility::parse(
        "AB$ Pump | Cost$ 1 SubCounter<1/Indestructible> | KW$ Indestructible | CounterNum$ 1 | "
        "ValidTgts$ Creature.Other"));
    EXPECT_FALSE(reasons.contains("param:Pump.CounterNum")) << reasons.join(",").toStdString();
}

TEST(T8245PumpCounterNum, PumpWithoutHintStillReads)
{
    const QStringList reasons = rules::checkAbilityLink(
        rules::ScriptAbility::parse("AB$ Pump | KW$ Indestructible | ValidTgts$ Creature.Other"));
    EXPECT_FALSE(reasons.contains("param:Pump.CounterNum")) << reasons.join(",").toStdString();
}
