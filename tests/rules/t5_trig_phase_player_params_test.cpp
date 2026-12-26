// T5B-TRIG-PHASE-PLAYER-PARAMS: player words beyond You/Opponent/Any and the Phase$ steps a trigger can narrow to.
// `CheckDefinedPlayer$` names a designation the server tracks (the monarch, the initiative) on every trigger mode;
// `Phase$` is read by SpellCast and Untaps as it already was by Phase and ChangesZone; the shared player-word reader
// knows Player.Other. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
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

/// The first ability's support for a made-up card whose T: line is @p trigger and whose Execute$ Trig runs @p link.
AbilitySupport supportOf(const QString &trigger, const QString &link = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert(QStringLiteral("Trig"), link);
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? AbilitySupport{} : support.abilities[0];
}

QString reasonsOf(const QString &trigger, const QString &link = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    return supportOf(trigger, link).reasons.join(QLatin1Char(','));
}

} // namespace

TEST(TrigPhasePlayerParams, CheckDefinedPlayerReadsTheTrackedDesignations)
{
    // One shared reader: every mode that lists CheckDefinedPlayer as unknown reads the same designations.
    EXPECT_EQ(
        specOf("Mode$ Always | CheckDefinedPlayer$ You.isMonarch | IsPresent$ Card.Self | Execute$ X").designation,
        TriggerSpec::DesignationCondition::YouAreMonarch);
    EXPECT_EQ(specOf("Mode$ Drawn | CheckDefinedPlayer$ Opponent.isMonarch | Execute$ X").designation,
              TriggerSpec::DesignationCondition::OpponentIsMonarch);
    EXPECT_EQ(
        specOf("Mode$ Attacks | ValidCard$ Card.Self | CheckDefinedPlayer$ You.hasInitiative | Execute$ X").designation,
        TriggerSpec::DesignationCondition::YouHaveInitiative);
    // A designation is an intervening "if": the server judges it beside the gate.
    EXPECT_TRUE(specOf("Mode$ Drawn | CheckDefinedPlayer$ You.isMonarch | Execute$ X").gate.conditional);

    EXPECT_TRUE(
        reasonsOf("Mode$ Always | CheckDefinedPlayer$ You.isMonarch | IsPresent$ Card.Self | Execute$ Trig").isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidCard$ Card.YouCtrl | CheckDefinedPlayer$ You.isMonarch | Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Attacks | ValidCard$ Card.Self | CheckDefinedPlayer$ You.hasInitiative | "
                          "Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ AttackersDeclared | AttackingPlayer$ Player.Opponent | AttackedTarget$ You | "
                          "CheckDefinedPlayer$ You.isMonarch | Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ ChangesZone | ValidCard$ Creature.Other | Origin$ Battlefield | Destination$ "
                          "Graveyard | CheckDefinedPlayer$ You.isMonarch | Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ DamageDoneOnce | CheckDefinedPlayer$ You.isMonarch | ValidSource$ Creature | "
                          "ValidTarget$ You | Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckDefinedPlayer$ You.isMonarch | "
                          "Execute$ Trig")
                    .isEmpty());
}

TEST(TrigPhasePlayerParams, CheckDefinedPlayerKeepsWordsTheServerCannotJudge)
{
    // Not a designation: a remembered player on their own stays manual (their counters are read since t8-771, the
    // most life since #2487, the crime history since #2541, the most-of-type gate since the player-filter slice: each
    // is judged by phaseGateHolds).
    const QStringList unsupported = {"Mode$ Always | CheckDefinedPlayer$ Player.IsRemembered | IsPresent$ Card.Self | "
                                     "Execute$ X"};
    for (const QString &params : unsupported) {
        const TriggerSpec spec = specOf(params);
        EXPECT_EQ(spec.designation, TriggerSpec::DesignationCondition::None) << params.toStdString();
        EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-param:") + spec.mode +
                                              QStringLiteral(".CheckDefinedPlayer")))
            << params.toStdString();
    }
    const TriggerSpec mostType = specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | CheckDefinedPlayer$ "
                                        "Player.withMostTypeWizardOnly | Execute$ X");
    EXPECT_EQ(mostType.designation, TriggerSpec::DesignationCondition::PlayerWithMostType);
    EXPECT_EQ(mostType.designationType, QStringLiteral("Wizard"));
    EXPECT_FALSE(mostType.unsupported.contains(QStringLiteral("trigger-param:Phase.CheckDefinedPlayer")));
    const TriggerSpec crime = specOf("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                     "CheckDefinedPlayer$ You.committedCrimeThisTurn | Execute$ X");
    EXPECT_EQ(crime.designation, TriggerSpec::DesignationCondition::YouCommittedCrimeThisTurn);
    EXPECT_FALSE(crime.unsupported.contains(QStringLiteral("trigger-param:DamageDone.CheckDefinedPlayer")));
}

TEST(TrigPhasePlayerParams, PlayerWordsReadOnlyWhatTheFilterCanJudge)
{
    TriggerSpec::PlayerFilter filter = TriggerSpec::PlayerFilter::Monarch;
    EXPECT_TRUE(eventparams::playerFilter(QStringLiteral("You"), filter));
    EXPECT_EQ(filter, TriggerSpec::PlayerFilter::You);
    // Player.Other is every player but the watcher's controller, the same as Opponent.
    for (const char *who : {"Opponent", "Player.Opponent", "Player.Other"}) {
        EXPECT_TRUE(eventparams::playerFilter(QLatin1String(who), filter)) << who;
        EXPECT_EQ(filter, TriggerSpec::PlayerFilter::Opponent) << who;
    }
    EXPECT_TRUE(eventparams::playerFilter(QStringLiteral("Player"), filter));
    EXPECT_EQ(filter, TriggerSpec::PlayerFilter::Any);
    // Who acts is not known at parse time: a word the filter cannot judge is never guessed.
    EXPECT_FALSE(eventparams::playerFilter(QStringLiteral("Player.Active"), filter));
    EXPECT_FALSE(eventparams::playerFilter(QStringLiteral("Opponent.Active"), filter));
    // The property words are read only where the matcher judges them: a base-word caller refuses them.
    EXPECT_FALSE(eventparams::playerFilter(QStringLiteral("Player.IsRemembered"), filter));
    EXPECT_FALSE(eventparams::playerFilter(QStringLiteral("Player.EnchantedBy"), filter));
    // The Drawn mode reads it: Player.Other stands. #2209 judges the Active forms from the event (the drawing player is
    // the turn player); #2541 judges a `controls<Type>` qualifier from the drawing player's board facts, while a
    // qualifier the board facts cannot answer still keeps the reason.
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidPlayer$ Player.Other | Execute$ Trig").isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidPlayer$ Player.Active | Number$ 2 | Execute$ Trig").isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+controlsArtifact.namedWedding Ring | "
                          "Number$ 2 | Execute$ Trig")
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("Mode$ Drawn | ValidPlayer$ Player.Opponent+wasAttackedThisTurnBy Assassin.YouCtrl | "
                          "Number$ 2 | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:Drawn.ValidPlayer")));
}

TEST(TrigPhasePlayerParams, PhaseStepsCoverEveryForm)
{
    // Combat steps, ranges (closed and open to the end of the turn) and both mains.
    EXPECT_EQ(specOf("Mode$ Phase | Phase$ Declare Attackers | Execute$ X").phase, 5);
    EXPECT_EQ(specOf("Mode$ Phase | Phase$ BeginCombat->EndCombat | Execute$ X").eventPhases,
              QList<int>({4, 5, 6, 7, 8}));
    EXPECT_EQ(specOf("Mode$ Phase | Phase$ Upkeep-> | Execute$ X").eventPhases.size(), 10);
    const TriggerSpec mains = specOf("Mode$ Phase | Phase$ Main | Execute$ X");
    EXPECT_EQ(mains.phase, 3);
    EXPECT_EQ(mains.secondPhase, 9);
    // A step no one has priority in: Untap is only read for a line the server runs there, Cleanup now runs its
    // triggers, so an ordinary line is read there too (t8-500).
    const TriggerSpec cleanup = specOf("Mode$ Phase | Phase$ Cleanup | Execute$ X");
    EXPECT_EQ(cleanup.phase, 11);
    EXPECT_TRUE(cleanup.unsupported.isEmpty()) << cleanup.unsupported.join(",").toStdString();
    EXPECT_TRUE(specOf("Mode$ Phase | Phase$ Untap | Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Phase.Phase")));
    EXPECT_TRUE(specOf("Mode$ Phase | Phase$ Cleanup | Static$ True | Execute$ X").eventPhases.contains(11));
    EXPECT_TRUE(specOf("Mode$ Phase | Phase$ Untap | Static$ True | Execute$ X").eventPhases.contains(0));
    EXPECT_TRUE(specOf("Mode$ Phase | Phase$ Bogus | Execute$ X")
                    .unsupported.contains(QStringLiteral("trigger-param:Phase.Phase")));
}

TEST(TrigPhasePlayerParams, PhaseStepsMatchTheEventPhase)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    const TriggerSpec combat = specOf("Mode$ Phase | Phase$ BeginCombat->EndCombat | Execute$ X");
    TriggerContext context;
    context.phase = 4;
    EXPECT_TRUE(rule->matches(combat, context));
    context.phase = 3;
    EXPECT_FALSE(rule->matches(combat, context));
    // Both mains count as one kind: Main2 is the second entry of the list.
    const TriggerSpec mains = specOf("Mode$ Phase | Phase$ Main | Execute$ X");
    context.phase = 9;
    EXPECT_TRUE(rule->matches(mains, context));
}

TEST(TrigPhasePlayerParams, SpellCastAndUntapsNarrowByPhase)
{
    const TriggerSpec cast = specOf("Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | Phase$ "
                                    "Main1,Main2 | Execute$ X");
    EXPECT_TRUE(cast.unsupported.isEmpty());
    EXPECT_EQ(cast.eventPhases, QList<int>({3, 9}));
    EXPECT_TRUE(specOf("Mode$ SpellCast | ValidCard$ Card | Phase$ BeginCombat->EndCombat | Execute$ X")
                    .eventPhases.contains(5));

    const TriggerSpec untaps = specOf("Mode$ Untaps | Phase$ Untap | ValidCard$ Card.Self | Execute$ X");
    EXPECT_TRUE(untaps.unsupported.isEmpty());
    EXPECT_EQ(untaps.eventPhases, QList<int>({0}));

    EXPECT_TRUE(reasonsOf("Mode$ SpellCast | ValidCard$ Instant | Phase$ Bogus | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:SpellCast.Phase")));
    EXPECT_TRUE(reasonsOf("Mode$ Untaps | Phase$ Bogus | ValidCard$ Card.Self | Execute$ Trig")
                    .contains(QStringLiteral("trigger-param:Untaps.Phase")));
}
