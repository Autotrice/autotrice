/** @file effect_handler_thread_stress_test.cpp
 *  @brief #4677: many game threads use EffectHandlerRegistry and its shared handlers at once.
 *  @ingroup Tests
 *
 *  The threads do what the first resolves of BidLife, Clash and TwoPiles on several games do: make the registry (the
 *  one lazy step left), look handlers up, expand those links and plan TwoPiles on the one handler all games share.
 *  Nothing may register a handler meanwhile: add() is private, so only the lookups and the handlers are exercised.
 *
 *  Keep this the only TEST here that touches the registry first, so that the threads are the ones to make it. A data
 *  race need not show without ThreadSanitizer; the missing-handler checks don't depend on timing.
 */

#include "game/effect_handler.h"
#include "game/effects/bid_life_expand.h"
#include "game/effects/minigame_expand.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <array>
#include <barrier>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <thread>
#include <vector>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it); nothing here draws from it.

namespace
{
constexpr int kThreads = 8;
constexpr int kLookupRounds = 200;
constexpr int kPileRounds = 200;
/// Plans in flight per thread: enough for a hash of piles to grow while other threads use theirs.
constexpr int kPilesPerThread = 32;

const std::array<QString, 3> kOnceLazy = {QStringLiteral("BidLife"), QStringLiteral("Clash"),
                                          QStringLiteral("TwoPiles")};

/// What one thread saw. Read after the join: GoogleTest's assertions are not safe on several threads everywhere.
struct Seen
{
    QHash<QString, const EffectHandler *> handlers; ///< the first answer for each API
    QStringList failures;

    void fail(const QString &what)
    {
        if (failures.size() < 5) {
            failures.append(what);
        }
    }
};

/// Expands a BidLife and a TwoPiles link the way a resolve does. Neither needs a game: the BidLife has lost its
/// target, and the piles have no sub-abilities.
void expandLinks(Seen &seen)
{
    const rules::CardFace face;
    const auto ask = [](const PromptSpec &, QStringList &) { return false; };
    const auto splice = [](const rules::ScriptAbility &) {};
    const auto remember = [](auto &&...) {};
    const auto definedPlayers = [](const QString &) { return QList<Server_Player *>(); };
    QList<rules::ScriptAbility> chain;
    bool halted = false;
    QString refusal;

    const rules::ScriptAbility bid = rules::ScriptAbility::parse(QStringLiteral("SP$ BidLife"));
    if (!bidlifeexpand::expand(bid, face, nullptr, {}, chain, ask, splice, remember, /*targetsGone=*/true, halted,
                               refusal)) {
        seen.fail(QStringLiteral("BidLife was not expanded"));
    }
    const rules::ScriptAbility piles = rules::ScriptAbility::parse(QStringLiteral("SP$ TwoPiles"));
    const rules::CardScriptLibrary library;
    if (!minigames::expand(piles, face, library, nullptr, {}, chain, ask, splice, definedPlayers, halted, refusal)) {
        seen.fail(QStringLiteral("TwoPiles was not expanded"));
    }
    if (halted || chain.size() != 5) {
        seen.fail(QStringLiteral("expanding gave %1 links: %2").arg(chain.size()).arg(refusal));
    }
}

void lookUp(Seen &seen, const QStringList &apis)
{
    const EffectHandlerRegistry &registry = EffectHandlerRegistry::instance();
    for (const QString &api : apis) {
        const EffectHandler *handler = registry.find(api);
        if (!handler) {
            seen.fail(QStringLiteral("no handler for %1").arg(api));
            continue;
        }
        if (registry.findFamily(handler->family()) != handler) {
            seen.fail(QStringLiteral("the family of %1 has another handler").arg(api));
        }
        const EffectHandler *&first = seen.handlers[api];
        if (first && first != handler) {
            seen.fail(QStringLiteral("the handler of %1 changed").arg(api));
        }
        first = handler;
    }
}

/// Separates, reads and drops several sets of (empty) piles on the shared TwoPiles handler.
void planPiles(Seen &seen)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(kOnceLazy[2]);
    if (!handler) {
        seen.fail(QStringLiteral("no TwoPiles handler to plan with"));
        return;
    }
    const auto link = [](const char *step) {
        return rules::ScriptAbility::parse(
            QStringLiteral("SP$ TwoPiles | DefinedPiles$ Remembered,Imprinted | PileStep$ %1")
                .arg(QLatin1String(step)));
    };
    const std::array<rules::ScriptAbility, 4> steps = {link("Split"), link("Chosen"), link("Unchosen"),
                                                       link("Restore")};
    std::array<RememberedCards, kPilesPerThread> memories;
    const auto plan = [&](const rules::ScriptAbility &step, RememberedCards &memory) {
        EffectPlanContext ctx;
        ctx.remembered = &memory;
        EffectPlan out;
        return handler->plan(step, ctx, out);
    };
    for (int round = 0; round < kPileRounds; ++round) {
        for (RememberedCards &memory : memories) {
            memory.produced = true;
        }
        // Every plan takes each step before any takes the next, so all the piles are held at once.
        for (const rules::ScriptAbility &step : steps) {
            for (RememberedCards &memory : memories) {
                const QString why = plan(step, memory);
                if (!why.isEmpty()) {
                    seen.fail(QStringLiteral("round %1: %2").arg(round).arg(why));
                    return;
                }
            }
        }
        // Restore dropped the piles.
        if (plan(steps[1], memories[0]).isEmpty()) {
            seen.fail(QStringLiteral("round %1: piles outlived their plan").arg(round));
            return;
        }
    }
}
} // namespace

TEST(EffectHandlerThreadStressTest, GamesOnManyThreadsShareTheRegistry)
{
    std::array<Seen, kThreads> seen;
    std::barrier start(kThreads);
    std::vector<std::thread> threads;
    for (Seen &mine : seen) {
        threads.emplace_back([&start, &mine] {
            start.arrive_and_wait();
            // Before any expansion on this thread: these three were once added by the first game that expanded one.
            lookUp(mine, {kOnceLazy.begin(), kOnceLazy.end()});
            expandLinks(mine);
            const QStringList apis = EffectHandlerRegistry::instance().apis();
            for (int round = 0; round < kLookupRounds; ++round) {
                lookUp(mine, apis);
            }
            planPiles(mine);
        });
    }
    for (std::thread &thread : threads) {
        thread.join();
    }

    const QStringList apis = EffectHandlerRegistry::instance().apis();
    for (const Seen &mine : seen) {
        EXPECT_TRUE(mine.failures.isEmpty()) << mine.failures.join(QStringLiteral("; ")).toStdString();
        EXPECT_EQ(mine.handlers.size(), apis.size());
        EXPECT_EQ(mine.handlers, seen[0].handlers);
    }
}

// #4650: TwoPilesHandler::planStates() clears on refusal inside planSplit and via clearPlanState (called by
// runResolveSegment's scope guard on pause or refusal).
TEST(EffectHandlerThreadStressTest, TwoPilesClearsPlanStateOnRefusalAndScopeExit)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find(QStringLiteral("TwoPiles"));
    ASSERT_NE(handler, nullptr);
    const auto link = [](const char *step) {
        return rules::ScriptAbility::parse(
            QStringLiteral("SP$ TwoPiles | DefinedPiles$ Remembered,Imprinted | PileStep$ %1")
                .arg(QLatin1String(step)));
    };
    RememberedCards memory;
    auto plan = [&](const char *step) {
        EffectPlanContext ctx;
        ctx.remembered = &memory;
        EffectPlan out;
        return handler->plan(link(step), ctx, out);
    };

    memory.produced = true;
    EXPECT_TRUE(plan("Split").isEmpty());
    // Refusal inside a subsequent Split on the same address clears the previous state.
    memory.produced = false;
    EXPECT_FALSE(plan("Split").isEmpty());
    memory.produced = true;
    EXPECT_FALSE(plan("Chosen").isEmpty()) << "stale pile state survived a refused Split";

    // Scope-exit clearing (pause or refusal in a later link before Restore) drops the state too.
    EXPECT_TRUE(plan("Split").isEmpty());
    minigames::TwoPilesHandler::clearPlanState(&memory);
    EXPECT_FALSE(plan("Chosen").isEmpty()) << "pile state survived clearPlanState";
}
