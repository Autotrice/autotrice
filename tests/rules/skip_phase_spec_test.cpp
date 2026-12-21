/** @file skip_phase_spec_test.cpp
 *  @brief Support checks for `SkipPhase` (SKIP-PHASE): the steps, players and spans that are automated, and the reason
 *         each other form keeps.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasons(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(line));
}

TEST(SkipPhaseSpecTest, SupportedShapesPass)
{
    for (const char *line : {
             "DB$ SkipPhase | Step$ Draw",
             "DB$ SkipPhase | Defined$ You | Step$ Draw | Duration$ EndOfTurn",
             "SP$ SkipPhase | ValidTgts$ Player | Step$ Draw",
             "DB$ SkipPhase | ValidTgts$ Opponent | Phase$ BeginCombat | IsCurse$ True",
             "SP$ SkipPhase | ValidTgts$ Player | Phase$ BeginCombat | Duration$ NextThisTurn",
             "SP$ SkipPhase | ValidTgts$ Opponent | Phase$ BeginCombat | Start$ FromNext | "
             "Duration$ UntilTheEndOfTargetedNextTurn",
         }) {
        EXPECT_EQ(reasons(line), QStringList{}) << line;
    }
}

TEST(SkipPhaseSpecTest, OtherStepsAndPhasesKeepAReason)
{
    // Untap and Main are read (extra_turn.cpp); other steps and phases are not.
    EXPECT_EQ(reasons("DB$ SkipPhase | Step$ Untap"), QStringList{});
    EXPECT_EQ(reasons("DB$ SkipPhase | Phase$ Main"), QStringList{});
    EXPECT_EQ(reasons("DB$ SkipPhase | Step$ Upkeep"), QStringList{"phase:SkipPhase.Upkeep"});
    EXPECT_EQ(reasons("DB$ SkipPhase | Phase$ End"), QStringList{"phase:SkipPhase.End"});
    EXPECT_FALSE(reasons("DB$ SkipPhase | Defined$ You").isEmpty());
    EXPECT_FALSE(reasons("DB$ SkipPhase | Step$ Draw | Phase$ BeginCombat").isEmpty());
}

TEST(SkipPhaseSpecTest, OtherSpansKeepAReason)
{
    for (const char *line : {
             "DB$ SkipPhase | Step$ Draw | Duration$ Permanent",
             "DB$ SkipPhase | Step$ Draw | Start$ FromNext",
             "SP$ SkipPhase | ValidTgts$ Player | Step$ Draw | Start$ FromNext | Duration$ EndOfTurn",
             "SP$ SkipPhase | ValidTgts$ Player | Step$ Draw | Duration$ UntilTheEndOfTargetedNextTurn",
             "DB$ SkipPhase | Step$ Draw | Start$ FromNext | Duration$ UntilTheEndOfTargetedNextTurn",
         }) {
        EXPECT_FALSE(reasons(line).isEmpty()) << line;
    }
}

TEST(SkipPhaseSpecTest, OnlyPlayersAreTargets)
{
    EXPECT_FALSE(reasons("SP$ SkipPhase | ValidTgts$ Creature | Step$ Draw").isEmpty());
    EXPECT_FALSE(reasons("DB$ SkipPhase | Step$ Draw | NumTurns$ 2").isEmpty());
}

} // namespace
