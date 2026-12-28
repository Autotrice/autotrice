/** @file t8_291_amount_and_count_reader_smaller_keys_part_p1_test.cpp
 *  @brief T8-291 amount and count reader, smaller keys (part 1): a Pump's `CanBlockAmount$ N` ("can block an
 *         additional creature this turn") is read as a fixed count of extra blockers. Made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList linkReasons(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

TEST(AmountCountReaderSmallerKeysP1, PumpReadsCanBlockAmount)
{
    const QString line = QStringLiteral("DB$ Pump | Defined$ Targeted | NumAtt$ +2 | NumDef$ +2 | CanBlockAmount$ 1");
    EXPECT_TRUE(linkReasons(line).isEmpty()) << joined(linkReasons(line)).toStdString();
    const QString two = QStringLiteral("DB$ Pump | Defined$ Self | CanBlockAmount$ 2");
    EXPECT_TRUE(linkReasons(two).isEmpty()) << joined(linkReasons(two)).toStdString();
}

TEST(AmountCountReaderSmallerKeysP1, PumpRefusesANonFixedCanBlockAmount)
{
    const QStringList reasons = linkReasons(QStringLiteral("DB$ Pump | Defined$ Self | CanBlockAmount$ X"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Pump.CanBlockAmount"))) << joined(reasons).toStdString();
    const QStringList zero = linkReasons(QStringLiteral("DB$ Pump | Defined$ Self | CanBlockAmount$ 0"));
    EXPECT_TRUE(zero.contains(QStringLiteral("param:Pump.CanBlockAmount"))) << joined(zero).toStdString();
}

TEST(AmountCountReaderSmallerKeysP1, AbilityCardIsSupported)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test Swarm\nManaCost:2 G\nTypes:Creature Frog\nPT:1/4\n"
        "A:AB$ Pump | Cost$ 1 G | Defined$ Self | CanBlockAmount$ 1 | SpellDescription$ Blocks one more.\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces.first());
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().reasons.isEmpty()) << joined(support.abilities.first().reasons).toStdString();
}
