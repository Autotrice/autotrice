#include "game/server_turn_hooks.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
// Hooks in these unit tests never touch the Server_Game reference; bind a non-null address to avoid null-ref UB.
Server_Game &dummyGame()
{
    alignas(void *) static unsigned char storage[sizeof(void *)] = {};
    return *reinterpret_cast<Server_Game *>(storage);
}
} // namespace

TEST(TurnHooks, TurnEndedHooksRunInRegistrationOrder)
{
    Server_TurnHooks hooks;
    QList<int> order;
    hooks.addTurnEnded([&](Server_Game &) { order.append(1); });
    hooks.addTurnEnded([&](Server_Game &) { order.append(2); });
    hooks.addTurnEnded([&](Server_Game &) { order.append(3); });
    EXPECT_EQ(hooks.turnEndedCount(), 3);

    hooks.runTurnEnded(dummyGame());
    EXPECT_EQ(order, (QList<int>{1, 2, 3}));
    hooks.runTurnEnded(dummyGame());
    EXPECT_EQ(order.size(), 6);
}

TEST(TurnHooks, PhaseBeganHooksGetBothPhasesInOrder)
{
    Server_TurnHooks hooks;
    QList<int> seen;
    hooks.addPhaseBegan([&](Server_Game &, int from, int to) { seen << 10 + from << 20 + to; });
    hooks.addPhaseBegan([&](Server_Game &, int, int) { seen << 99; });

    hooks.runPhaseBegan(dummyGame(), 2, 4);
    EXPECT_EQ(seen, (QList<int>{12, 24, 99}));
}

TEST(TurnHooks, EmptyListsAreHarmlessAndIndependent)
{
    Server_TurnHooks hooks;
    hooks.runTurnEnded(dummyGame());
    hooks.runPhaseBegan(dummyGame(), -1, 0);

    int turns = 0;
    hooks.addTurnEnded([&](Server_Game &) { ++turns; });
    hooks.runPhaseBegan(dummyGame(), 0, 1);
    EXPECT_EQ(turns, 0);
    EXPECT_EQ(hooks.phaseBeganCount(), 0);
}

using phasetrack::matchSkip;
using phasetrack::Skip;
using phasetrack::SkipMatch;

TEST(TurnHooks, PhaseSkipRedirectsOnlyWhenTheMoveEntersTheSkippedRun)
{
    const QList<Skip> combat{{0x1Fu << 4, 0}}; // begin combat through end of combat, the next one
    SkipMatch match = matchSkip(combat, 3, 4);
    EXPECT_EQ(match.index, 0);
    EXPECT_EQ(match.runStart, 4);
    EXPECT_EQ(match.runEnd, 8);
    EXPECT_TRUE(match.redirect) << "entering the combat skips the whole combat";

    match = matchSkip(combat, 3, 9);
    EXPECT_EQ(match.index, 0) << "a manual jump past combat still uses the skip";
    EXPECT_FALSE(match.redirect) << "but it lands where the jump wanted to go";

    match = matchSkip(combat, 6, 8);
    EXPECT_EQ(match.index, 0);
    EXPECT_FALSE(match.redirect) << "already inside the combat: its steps are not skipped";

    EXPECT_EQ(matchSkip(combat, 9, 3).index, -1) << "moving backwards uses nothing";
    EXPECT_EQ(matchSkip(combat, 9, 10).index, -1);
}

TEST(TurnHooks, PhaseSkipCoversTheSeparateRunsOfOneEntry)
{
    const QList<Skip> mains{{(1u << 3) | (1u << 9), 2}}; // Phase$ Main, every one this turn
    EXPECT_TRUE(matchSkip(mains, 1, 3).redirect);
    const SkipMatch intoSecond = matchSkip(mains, 3, 9);
    EXPECT_EQ(intoSecond.index, 0);
    EXPECT_EQ(intoSecond.runStart, 9);
    EXPECT_EQ(intoSecond.runEnd, 9);
    EXPECT_TRUE(intoSecond.redirect) << "landing in the second main phase skips it too";
    EXPECT_EQ(matchSkip(mains, 1, 2).index, -1);
}

TEST(TurnHooks, PhaseSkipUntapIsEnteredFromNoPhase)
{
    const QList<Skip> untap{{1u, 0}};
    const SkipMatch match = matchSkip(untap, -1, 0);
    EXPECT_EQ(match.index, 0);
    EXPECT_TRUE(match.redirect);
}

TEST(TurnHooks, TheShortestSpanWinsThenTheEarliest)
{
    const QList<Skip> entries{{1u << 2, 2}, {1u << 2, 0}, {1u << 2, 0}};
    EXPECT_EQ(matchSkip(entries, 1, 2).index, 1);
}
