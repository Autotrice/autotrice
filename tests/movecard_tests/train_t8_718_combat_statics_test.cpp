/** @file train_t8_718_combat_statics_test.cpp
 *  @brief t8-718: the combat statics CanAttackIfHaste, BlockTapped, CanBlockIfReach, PlayerMustAttack and
 *         CanAttackDefender's ValidAttacked$ are read (made-up scripts only); a form the server can't judge stays
 *         refused.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
FaceSupport supportOf(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *staticLine)
{
    const FaceSupport s = supportOf(staticLine);
    return !s.vetoed;
}

CombatRestriction parsed(const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return CombatRestriction::parse(CardScript::parse(text).faces[0].statics.value(0));
}
} // namespace

TEST(T8CombatStatics, HasteAttackIsReadWithItsCardAndTargetFilters)
{
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Card.Self+!ThisTurnEntered"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy"));
    EXPECT_TRUE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl"));
    EXPECT_EQ(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").kind,
              CombatRestriction::HasteAttack);
    EXPECT_TRUE(parsed("S:Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl").hasteOpponentsOnly);
    // A target filter the server can't judge stays refused.
    EXPECT_FALSE(supported("S:Mode$ CanAttackIfHaste | ValidTarget$ Player.Other"));
}

TEST(T8CombatStatics, BlockTappedAndReachBlockAreRead)
{
    EXPECT_TRUE(supported("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ BlockTapped | ValidCard$ Creature.tapped+YouCtrl").kind, CombatRestriction::BlockTapped);
    EXPECT_TRUE(supported("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self"));
    EXPECT_EQ(parsed("S:Mode$ CanBlockIfReach | ValidAttacker$ Dragon | ValidBlocker$ Card.Self").kind,
              CombatRestriction::ReachBlock);
}

TEST(T8CombatStatics, PlayerMustAttackIsReadForOpponentsOnly)
{
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent"));
    EXPECT_TRUE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ You,Planeswalker.YouCtrl"));
    EXPECT_EQ(parsed("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent").kind, CombatRestriction::PlayerMustAttack);
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ You"));
    EXPECT_FALSE(supported("S:Mode$ PlayerMustAttack | ValidPlayer$ Opponent | MustAttack$ Player.Other"));
}

TEST(T8CombatStatics, CanAttackDefenderReadsAttackedYouTheirLastTurn)
{
    const char *line =
        "S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.attackedYouTheirLastTurn";
    EXPECT_TRUE(supported(line));
    EXPECT_TRUE(parsed(line).defenderAttackedYouLastTurn);
    EXPECT_FALSE(supported("S:Mode$ CanAttackDefender | ValidCard$ Card.Self | ValidAttacked$ Player.Other"));
}
