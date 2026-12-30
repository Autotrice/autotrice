#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/server_card.h"

#include <cstdint>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

Server_Card *fakeCard(std::uintptr_t address)
{
    // A card is never dereferenced by the helpers under test unless the refusal names it, so a stand-in address is
    // enough.
    return reinterpret_cast<Server_Card *>(address);
}

TEST(LiveCards, KeepsOrderAndDropsOnlyTheLeavingCards)
{
    Server_Card *a = fakeCard(0x10);
    Server_Card *b = fakeCard(0x20);
    Server_Card *c = fakeCard(0x30);
    EffectPlanContext ctx;
    ctx.isLeaving = [b](const Server_Card *card) { return card == b; };
    const QList<Server_Card *> live = effectsupport::liveCards(ctx, {a, b, c});
    ASSERT_EQ(live.size(), 2);
    EXPECT_EQ(live[0], a);
    EXPECT_EQ(live[1], c);
}

TEST(LiveCards, KeepsEveryCardWhenTheContextHasNoIsLeaving)
{
    EffectPlanContext bare;
    EXPECT_EQ(effectsupport::liveCards(bare, {fakeCard(0x10), fakeCard(0x20)}).size(), 2);
}

TEST(LiveCards, LivePermanentsOfAPlayerlessSeatIsEmpty)
{
    EffectPlanContext ctx;
    EXPECT_TRUE(effectsupport::livePermanentsOf(ctx, nullptr).isEmpty());
}

TEST(LiveSubjects, SkipKeepsCardlessEntriesAndDropsLeavingOnes)
{
    Server_Card *gone = fakeCard(0x10);
    Server_Card *stays = fakeCard(0x20);
    EffectTarget leaving;
    leaving.card = gone;
    EffectTarget playerOnly;
    EffectTarget live;
    live.card = stays;
    EffectPlanContext ctx;
    ctx.isLeaving = [gone](const Server_Card *card) { return card == gone; };
    QList<EffectTarget> kept;
    EXPECT_TRUE(
        effectsupport::liveSubjects(ctx, {leaving, playerOnly, live}, effectsupport::LeavingPolicy::Skip, "x", kept)
            .isEmpty());
    ASSERT_EQ(kept.size(), 2);
    EXPECT_EQ(kept[0].card, nullptr);
    EXPECT_EQ(kept[1].card, stays);
}

} // namespace
