/** @file counter_put_all_plan_test.cpp
 *  @brief PutCounterAll plans through the counter handler: only inside the resolver's own plan, a guard may wrap it,
 *         and a targeted set names exactly one player. The plain PutCounter and RemoveCounter forms stay out of the
 *         handler (three places depend on that: replacement-body routing, the guard check, the late-amount refusal).
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effects/guarded_effect.h"
#include "game/effects/resolve_arms.h"

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

rules::ScriptAbility linkOf(const QString &api, const QList<QPair<QString, QString>> &params)
{
    rules::ScriptAbility link;
    link.api = api;
    link.params = params;
    return link;
}

const QList<QPair<QString, QString>> kPutAll = {{"ValidCards", "Creature"},
                                                {"CounterType", "P1P1"},
                                                {"CounterNum", "1"}};

TEST(CounterPutAllPlanTest, OnlyPutCounterAllIsOnTheHandlerPath)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("PutCounterAll");
    ASSERT_NE(handler, nullptr);
    EXPECT_TRUE(handler->handles(linkOf("PutCounterAll", kPutAll)));
    // The plain forms still resolve in the resolver: handles() must keep refusing them.
    const QList<QPair<QString, QString>> plain = {{"Defined", "Self"}, {"CounterType", "P1P1"}, {"CounterNum", "1"}};
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("PutCounter", plain)));
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("RemoveCounter", plain)));
    // handles() takes it, but guard checks go by the parser's rule and still read it as having no handler.
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("PutCounterAll", kPutAll)));
}

/// A guarded PutCounterAll stays by hand, as before the handler took it: the parser does not offer a guarded one
/// (script_support.cpp builtInGuardable and its registry lack PutCounterAll), and the server's guard checks say the
/// same, so a card the parser lets through never reaches a guard the arm cannot wrap.
TEST(CounterPutAllPlanTest, AGuardedPutCounterAllStaysByHand)
{
    QList<QPair<QString, QString>> guarded = kPutAll;
    guarded.push_back(qMakePair(QStringLiteral("ConditionCheckSVar"), QStringLiteral("X")));
    guarded.push_back(qMakePair(QStringLiteral("ConditionSVarCompare"), QStringLiteral("GE1")));
    const QMap<QString, QString> svars = {{"X", "Count$Valid Creature.YouCtrl"}};
    const rules::ScriptAbility link = linkOf("PutCounterAll", guarded);
    EXPECT_FALSE(guardedeffect::canGuard(link, &svars));
    EXPECT_FALSE(guardedeffect::canGuard(link, &svars, true, true));
    EXPECT_FALSE(guardedeffect::canGuardArm(link, &svars, false));
}

TEST(CounterPutAllPlanTest, ABodyWithoutTheResolversPlanRefusesIt)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("PutCounterAll");
    ASSERT_NE(handler, nullptr);
    EffectPlanContext ctx; // a replacement body's context: no planned steps, no remembered set
    EffectPlan out;
    const QString refusal = handler->plan(linkOf("PutCounterAll", kPutAll), ctx, out);
    EXPECT_FALSE(refusal.isEmpty());
    EXPECT_TRUE(out.steps.isEmpty());
}

} // namespace
