/** @file pump_cant_attack_or_block_rules_test.cpp
 *  @brief Pump `KW$ HIDDEN CARDNAME can't attack or block.` expands into two keywords. Rules side only.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(PumpCantAttackOrBlockRules, TextExpandsIntoTwoKeywords)
{
    QStringList bad;
    EXPECT_EQ(pumpKeywords(QStringLiteral("HIDDEN CARDNAME can't attack or block. & Flying"), &bad),
              (QStringList{QString::fromLatin1(kPumpCantBlock), QString::fromLatin1(kPumpCantAttack),
                           QStringLiteral("Flying")}));
    EXPECT_TRUE(bad.isEmpty());
    EXPECT_TRUE(hiddenPumpKeyword(QStringLiteral("HIDDEN CARDNAME can't attack or block.")).isEmpty());
    EXPECT_TRUE(checkAbilityLink(
                    ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME can't attack or block."))
                    .isEmpty());
    // T5A-PUMP-KW-SIMPLE: the single restriction reads the same marker, with or without HIDDEN.
    EXPECT_EQ(pumpKeywords(QStringLiteral("HIDDEN CARDNAME can't attack.")),
              QStringList{QString::fromLatin1(kPumpCantAttack)});
    EXPECT_EQ(pumpKeywords(QStringLiteral("CARDNAME can't block.")), QStringList{QString::fromLatin1(kPumpCantBlock)});
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | KW$ HIDDEN CARDNAME can't attack."))
            .isEmpty());
}

TEST(PumpCantAttackOrBlockRules, KwChoiceStaysManual)
{
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse(
                         "SP$ Pump | ValidTgts$ Creature | KWChoice$ HIDDEN CARDNAME can't attack or block.,Flying"))
                     .isEmpty());
}
