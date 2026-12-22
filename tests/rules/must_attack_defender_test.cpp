/** @file must_attack_defender_test.cpp
 *  @brief Parsing of the `MustAttack$` defender forms.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/combat_restriction.h>

using namespace rules;

TEST(MustAttackDefender, NamesEachSupportedDefender)
{
    const auto parse = [](const char *who) {
        return CombatRestriction::parse(ScriptAbility::parse(
            QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature | MustAttack$ %1").arg(who)));
    };
    EXPECT_EQ(parse("Player.Other").defenderMask, CombatRestriction::OtherPlayer);
    EXPECT_EQ(parse("EffectSource").defenderMask, CombatRestriction::SourcePermanent);
    EXPECT_EQ(parse("EnchantedController").defenderMask, CombatRestriction::EnchantedController);
    EXPECT_TRUE(parse("Player.Other").isSupported());
    // automated by #2062: the player an Effect's ChoosePlayer link picked (stamped on the EffectStatic).
    EXPECT_EQ(parse("ChosenPlayer").defenderMask, CombatRestriction::ChosenPlayer);
    EXPECT_TRUE(parse("ChosenPlayer").isSupported());
    EXPECT_FALSE(parse("ChosenCard").isSupported());
}
