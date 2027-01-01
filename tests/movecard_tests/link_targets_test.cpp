/** @file link_targets_test.cpp
 *  @brief The linked-target readers: linkTargets, chainLinkTargets, parentLinkTargets.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_utils.h"

#include <QList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
Server_Card *fakeCard(std::uintptr_t n)
{
    return reinterpret_cast<Server_Card *>(n); // identity only, never dereferenced
}
} // namespace

TEST(LinkTargets, OwnListWinsOverSingleTarget)
{
    EffectPlanContext ctx;
    ctx.targets = {{nullptr, fakeCard(0x10), nullptr}};
    ctx.targetCard = fakeCard(0x20);
    const auto got = effectsupport::linkTargets(ctx);
    ASSERT_EQ(got.size(), 1);
    EXPECT_EQ(got.first().card, fakeCard(0x10));
}

TEST(LinkTargets, SingleTargetFallbackAndCardOnly)
{
    EffectPlanContext ctx;
    ctx.targetCard = fakeCard(0x20);
    EXPECT_EQ(effectsupport::linkTargets(ctx).size(), 1);
    ctx.targetCard = nullptr;
    EXPECT_TRUE(effectsupport::linkTargets(ctx).isEmpty());
}

TEST(LinkTargets, ChainTargetsBeatOwnAndFallBackToIt)
{
    EffectPlanContext ctx;
    ctx.targetCard = fakeCard(0x20);
    ASSERT_EQ(effectsupport::chainLinkTargets(ctx).size(), 1);
    EXPECT_EQ(effectsupport::chainLinkTargets(ctx).first().card, fakeCard(0x20));
    ctx.chainTargets = {{nullptr, fakeCard(0x30), nullptr}, {nullptr, fakeCard(0x40), nullptr}};
    EXPECT_EQ(effectsupport::chainLinkTargets(ctx).size(), 2);
}

TEST(LinkTargets, ParentTargetsBeatOwnAndFallBackToIt)
{
    EffectPlanContext ctx;
    ctx.targetCard = fakeCard(0x20);
    ASSERT_EQ(effectsupport::parentLinkTargets(ctx).size(), 1);
    EXPECT_EQ(effectsupport::parentLinkTargets(ctx).first().card, fakeCard(0x20));
    ctx.parentTargets = {{nullptr, fakeCard(0x30), nullptr}};
    ASSERT_EQ(effectsupport::parentLinkTargets(ctx).size(), 1);
    EXPECT_EQ(effectsupport::parentLinkTargets(ctx).first().card, fakeCard(0x30));
}
