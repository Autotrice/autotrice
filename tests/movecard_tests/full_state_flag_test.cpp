/** @file full_state_flag_test.cpp
 *  @brief web#856 C1: is_full_state is set on full game states only.
 *  @ingroup Tests
 */

#include "notice_state_test_fixture.h"

#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>

using FullStateFlagTest = notice_state_test::NoticeStateTestBase;

TEST_F(FullStateFlagTest, AJoinAndABroadcastAreMarkedFull)
{
    startGame();
    for (const int id : everyone()) {
        SCOPED_TRACE(id);
        EXPECT_TRUE(joined(id).is_full_state());
        EXPECT_TRUE(live(id).is_full_state());
    }
}

TEST_F(FullStateFlagTest, APartialStateEventIsNotMarked)
{
    startGame();
    (void)game->addExtraPhase(2, 2, 2, -1, 1);
    uis[0]->seen.clear();
    game->flushRulesState();
    const auto states = notice_state_test::statesIn(uis[0]->seen);
    ASSERT_FALSE(states.isEmpty());
    for (const Event_GameStateChanged &state : states) {
        EXPECT_TRUE(state.has_is_full_state());
        EXPECT_FALSE(state.is_full_state());
    }
}
