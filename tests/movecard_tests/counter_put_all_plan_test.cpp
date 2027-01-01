/** @file counter_put_all_plan_test.cpp
 *  @brief The counter handlers plan PutCounterAll and the plain PutCounter / RemoveCounter forms: only inside the
 *         resolver's own plan, and a targeted set names exactly one player. The plain forms are the handlers' too
 *         (handles() is true), but plainCounterForm() keeps them out of the guard check and the replacement-body
 *         routing, which run the families' own effects only.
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

TEST(CounterPutAllPlanTest, PlainCountersAndPutAllAreNotGuardedThroughTheHandlerClause)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("PutCounterAll");
    ASSERT_NE(handler, nullptr);
    EXPECT_TRUE(handler->handles(linkOf("PutCounterAll", kPutAll)));
    // The plain forms are planned by the counter handlers, yet a guard reads them through the built-in rule.
    const QList<QPair<QString, QString>> plain = {{"Defined", "Self"}, {"CounterType", "P1P1"}, {"CounterNum", "1"}};
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("PutCounter", plain)));
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("RemoveCounter", plain)));
    // handles() takes it, but guard checks go by the parser's rule and still read it as having no handler.
    EXPECT_FALSE(guardedeffect::hasHandler(linkOf("PutCounterAll", kPutAll)));
}

/// A branch arm is guarded through the handler clause only for the APIs the parser's armGuardable lets in, and it
/// excludes PutCounter and RemoveCounter: whatever the arm check says for their own-effect and pick forms (Adapt,
/// RemoveCounter All) comes from the built-in rule alone, as in the parser, never from the handler clause.
TEST(CounterPutAllPlanTest, CounterFormsReachABranchArmOnlyThroughTheBuiltInRule)
{
    const QMap<QString, QString> svars;
    const QList<QPair<QString, QString>> adapt = {
        {"Defined", "Self"}, {"CounterType", "P1P1"}, {"CounterNum", "1"}, {"Adapt", "True"}};
    const QList<QPair<QString, QString>> removeAll = {
        {"Defined", "Self"}, {"CounterType", "P1P1"}, {"CounterNum", "All"}, {"ValidTgts", "Creature"}};
    for (const auto &link : {linkOf("PutCounter", adapt), linkOf("RemoveCounter", removeAll)}) {
        EXPECT_EQ(guardedeffect::canGuardArm(link, &svars, false),
                  guardedeffect::canGuardBuiltIn(link, &svars, false, false, false, true) ||
                      guardedeffect::canGuardArmForm(link))
            << link.api.toStdString();
    }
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

TEST(CounterPutAllPlanTest, PlainPutAndRemoveAreTheHandlersAndRefuseWithoutTheResolversPlan)
{
    const QList<QPair<QString, QString>> plain = {{"Defined", "Self"}, {"CounterType", "P1P1"}, {"CounterNum", "1"}};
    for (const char *api : {"PutCounter", "RemoveCounter"}) {
        const rules::ScriptAbility link = linkOf(QString::fromLatin1(api), plain);
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(QString::fromLatin1(api));
        ASSERT_NE(handler, nullptr) << api;
        EXPECT_TRUE(handler->handles(link)) << api;
        EXPECT_TRUE(effecthandlers::plainCounterForm(link)) << api;
        EffectPlanContext ctx; // a replacement body's context: no planned steps, no remembered set
        EffectPlan out;
        EXPECT_FALSE(handler->plan(link, ctx, out).isEmpty()) << api;
        EXPECT_TRUE(out.steps.isEmpty()) << api;
    }
    // The forms the families plan as effects of their own are not plain.
    EXPECT_FALSE(effecthandlers::plainCounterForm(linkOf("PutCounter", {{"Defined", "Self"}, {"Adapt", "True"}})));
    EXPECT_FALSE(effecthandlers::plainCounterForm(
        linkOf("RemoveCounter", {{"Defined", "Self"}, {"CounterType", "Any"}, {"CounterNum", "1"}})));
}

} // namespace
