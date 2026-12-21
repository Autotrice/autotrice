// T6-TRIG-PHASE-PLAYER-PARAMS: the player words the trigger modes read beyond You/Opponent/Any, and the Phase$
// steps a trigger can narrow to. `ValidPlayer$` on the events that happen to a player (drawn, life, taps, counters)
// names who it happened to or who caused it; `FirstUpkeepThisGame$` is the game's first upkeep. Scripts are made-up
// cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/triggers/event_params.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerEventRule *ruleFor(TriggerSpec::Event event)
{
    return TriggerModeRegistry::instance().ruleFor(event);
}

} // namespace

TEST(T6TrigPhasePlayerParams, TapAndCounterModesReadWhoDidIt)
{
    // ValidPlayer$ You on the events that happen to a permanent: the player who tapped it or removed the
    // counters is the watcher's controller.
    const TriggerSpec taps = specOf("Mode$ Taps | ValidCard$ Creature.OppCtrl | ValidPlayer$ You | Execute$ X");
    EXPECT_TRUE(taps.unsupported.isEmpty());
    const TriggerSpec removed =
        specOf("Mode$ CounterRemoved | ValidCard$ Card | CounterType$ TIME | ValidPlayer$ You | Execute$ X");
    EXPECT_TRUE(removed.unsupported.isEmpty());
    // Counters put on a player (energy) raise no event, so ValidPlayer$ there stays manual rather than
    // pretending the trigger can fire.
    EXPECT_TRUE(specOf("Mode$ CounterAddedOnce | ValidCard$ Card | CounterType$ ENERGY | ValidPlayer$ You | "
                       "Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:CounterAddedOnce.ValidPlayer")));
}

TEST(T6TrigPhasePlayerParams, TapAndCounterMatchesNeedTheActor)
{
    const TriggerSpec taps = specOf("Mode$ Taps | ValidCard$ Card | ValidPlayer$ You | Execute$ X");
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Taps);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(rule->matches(taps, context));
    context.sourceIsController = false;
    EXPECT_FALSE(rule->matches(taps, context));
    // Who tapped is not known: the trigger never guesses.
    context.sourceKnown = false;
    EXPECT_FALSE(rule->matches(taps, context));

    const TriggerSpec removed = specOf("Mode$ CounterRemoved | ValidCard$ Card | ValidPlayer$ You | Execute$ X");
    const TriggerEventRule *removedRule = ruleFor(TriggerSpec::Event::CounterRemoved);
    ASSERT_NE(removedRule, nullptr);
    context = TriggerContext{};
    context.sourceKnown = true;
    context.sourceIsController = true;
    EXPECT_TRUE(removedRule->matches(removed, context));
    context.sourceIsController = false;
    EXPECT_FALSE(removedRule->matches(removed, context));
}

TEST(T6TrigPhasePlayerParams, EventPlayersReadActiveAndItsNegation)
{
    // Player.Active / Opponent.Active / Player.Opponent+!Active: the active player, or an opponent who is not.
    for (const char *who : {"Player.Active", "ActivePlayer"}) {
        EXPECT_FALSE(specOf(QStringLiteral("Mode$ Drawn | ValidPlayer$ %1 | Execute$ X").arg(QLatin1String(who)))
                         .unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")))
            << who;
    }
    EXPECT_FALSE(specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active | Execute$ X")
                     .unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
    EXPECT_FALSE(specOf("Mode$ LifeLost | ValidPlayer$ Opponent.Active | Execute$ X")
                     .unsupported.contains(QStringLiteral("trigger-param:LifeLost.ValidPlayer")));
    EXPECT_FALSE(specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+!Active | Execute$ X")
                     .unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
    // A further qualifier the context does not know stays manual.
    EXPECT_TRUE(specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+controlsArtifact.namedWedding Ring | "
                       "Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
}

TEST(T6TrigPhasePlayerParams, PhaseFirstUpkeepThisGameIsRead)
{
    const TriggerSpec spec = specOf("Mode$ Phase | FirstUpkeepThisGame$ True | Execute$ X");
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_EQ(spec.eventPhases, QList<int>({1}));
    // Only the True form is judged.
    EXPECT_TRUE(specOf("Mode$ Phase | FirstUpkeepThisGame$ Count$Foo | Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Phase.FirstUpkeepThisGame")));
}
