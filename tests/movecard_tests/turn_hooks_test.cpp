#include "game/server_turn_hooks.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>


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
