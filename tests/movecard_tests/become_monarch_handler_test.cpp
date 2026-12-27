/** @file become_monarch_handler_test.cpp
 *  @brief BecomeMonarch resolves through the Venture effect handler family (blk-04), not a built-in resolver step.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

TEST(BecomeMonarchHandlerTest, VentureFamilyOwnsBecomeMonarchAndTakeInitiative)
{
    const EffectHandler *monarch = EffectHandlerRegistry::instance().find(QStringLiteral("BecomeMonarch"));
    ASSERT_NE(monarch, nullptr);
    EXPECT_EQ(monarch->family(), QStringLiteral("Venture"));
    EXPECT_EQ(EffectHandlerRegistry::instance().find(QStringLiteral("TakeInitiative")), monarch);
}
