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
    // Counters put on a player (energy) raise an event since #2814 (Fabrication Module), so ValidPlayer$ is read
    // there. A player nobody can be is not.
    const TriggerSpec energy = specOf("Mode$ CounterAddedOnce | CounterType$ ENERGY | ValidPlayer$ You | Execute$ X");
    EXPECT_TRUE(energy.unsupported.isEmpty()) << energy.unsupported.join(',').toStdString();
    EXPECT_EQ(energy.player, TriggerSpec::PlayerFilter::You);
    EXPECT_TRUE(specOf("Mode$ CounterAddedOnce | CounterType$ ENERGY | ValidPlayer$ Nobody | Execute$ X")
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
    // A `controls<Type>` qualifier is judged from the event player's board facts (#2541); a further qualifier the
    // context does not know stays manual.
    const TriggerSpec ring =
        specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+controlsArtifact.namedWedding Ring | Execute$ X");
    EXPECT_FALSE(ring.unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
    EXPECT_EQ(ring.playerActive, 1);
    EXPECT_FALSE(ring.playerControls.source.isEmpty());
    EXPECT_TRUE(specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+wasAttackedThisTurnBy Assassin.YouCtrl | "
                       "Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
}

TEST(T6TrigPhasePlayerParams, ActivePlayerWordsMatchTheTurnPlayer)
{
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Drawn);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.drawNumber = 2;
    const TriggerSpec active = specOf("Mode$ Drawn | ValidPlayer$ Player.Active | Number$ 2 | Execute$ X");
    context.subjectIsTurnPlayer = true;
    EXPECT_TRUE(rule->matches(active, context));
    context.subjectIsTurnPlayer = false;
    EXPECT_FALSE(rule->matches(active, context));

    const TriggerSpec opponentNotActive = specOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+!Active | Execute$ X");
    context.subjectIsController = false;
    context.subjectIsTurnPlayer = false;
    EXPECT_TRUE(rule->matches(opponentNotActive, context));
    context.subjectIsTurnPlayer = true;
    EXPECT_FALSE(rule->matches(opponentNotActive, context));

    const TriggerEventRule *lifeLost = ruleFor(TriggerSpec::Event::LifeLost);
    ASSERT_NE(lifeLost, nullptr);
    const TriggerSpec opponentActive = specOf("Mode$ LifeLost | ValidPlayer$ Opponent.Active | Execute$ X");
    context = TriggerContext{};
    context.subjectIsController = false;
    context.subjectIsTurnPlayer = true;
    EXPECT_TRUE(lifeLost->matches(opponentActive, context));
    context.subjectIsTurnPlayer = false;
    EXPECT_FALSE(lifeLost->matches(opponentActive, context));
}

TEST(T6TrigPhasePlayerParams, PhaseFirstUpkeepThisGameMatchesOnlyThatUpkeep)
{
    const TriggerEventRule *rule = ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    const TriggerSpec spec = specOf("Mode$ Phase | FirstUpkeepThisGame$ True | Execute$ X");
    TriggerContext context;
    context.phase = 1;
    context.firstUpkeepThisGame = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.firstUpkeepThisGame = false;
    EXPECT_FALSE(rule->matches(spec, context));
    // Another step of the turn is not the first upkeep, even in the game's first turn.
    context.phase = 2;
    context.firstUpkeepThisGame = true;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T6TrigPhasePlayerParams, CheckDefinedPlayerConditionsTheGateCannotJudgeStayManual)
{
    // Remembered players' counters are not designations the server holds: the reason stays until the gate
    // (server_rules_support.cpp) can measure them. The most life is read since #2487, the crime history since
    // #2541 (the turn history's per-player crime count), the most-of-type gate since the player-filter slice.
    for (const char *word : {"Player.IsRemembered+counters_EQ0_Contract"}) {
        EXPECT_TRUE(specOf(QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckDefinedPlayer$ %1 | "
                                          "Execute$ X")
                               .arg(QLatin1String(word)))
                        .unsupported.contains(QStringLiteral("trigger-param:Phase.CheckDefinedPlayer")))
            << word;
    }
    const TriggerSpec mostType =
        specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckDefinedPlayer$ Player.withMostTypeWizardOnly | "
               "Execute$ X");
    EXPECT_EQ(mostType.designation, TriggerSpec::DesignationCondition::PlayerWithMostType);
    EXPECT_FALSE(mostType.unsupported.contains(QStringLiteral("trigger-param:Phase.CheckDefinedPlayer")));
    const TriggerSpec crime =
        specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckDefinedPlayer$ You.committedCrimeThisTurn | "
               "Execute$ X");
    EXPECT_EQ(crime.designation, TriggerSpec::DesignationCondition::YouCommittedCrimeThisTurn);
    EXPECT_FALSE(crime.unsupported.contains(QStringLiteral("trigger-param:Phase.CheckDefinedPlayer")));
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
