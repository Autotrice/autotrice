/** @file cant_attack_checksvar_test.cpp
 *  @brief CantAttack gated by CheckSVar$/SVarCompare$ on damage dealt to opponents this turn.
 *  @ingroup Tests
 */
#include <gtest/gtest.h>
#include <memory>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/turn_history.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars = {{"X", "PlayerCountPropertyYou$DamageToOppsThisTurn"}};

CombatRestriction parse()
{
    return CombatRestriction::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self | CheckSVar$ X | SVarCompare$ LT1")));
}
} // namespace

TEST(CantAttackCheckSVar, ParsesAndIsMeasurable)
{
    const CombatRestriction restriction = parse();
    EXPECT_TRUE(restriction.isSupported()) << restriction.reasons.join(';').toStdString();
    EXPECT_TRUE(restriction.condition.unmeasurable(kSvars).isEmpty());
    EXPECT_FALSE(restriction.condition.unmeasurable({}).isEmpty()); // SVar missing: stays manual
}

TEST(CantAttackCheckSVar, GateHoldsOnlyUntilAnOpponentIsDamaged)
{
    const CombatRestriction restriction = parse();
    auto history = std::make_shared<TurnHistory>();
    BoardView board;
    board.viewerId = 1;
    board.opponentIds = {2, 3};
    board.turnHistory = history;
    EXPECT_EQ(restriction.condition.evaluate(restriction.condition.measure(board, kSvars)), Match::Yes);
    history->damageTaken[1] = 5; // damage to you doesn't count
    EXPECT_EQ(restriction.condition.evaluate(restriction.condition.measure(board, kSvars)), Match::Yes);
    history->damageTaken[3] = 2;
    EXPECT_EQ(restriction.condition.evaluate(restriction.condition.measure(board, kSvars)), Match::No);
}
