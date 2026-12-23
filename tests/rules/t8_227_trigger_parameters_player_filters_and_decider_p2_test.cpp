// t8-227 part 2: trigger-level parameters that name a player or decide a may: OptionalDecider$, CheckDefinedPlayer$
// and ValidPlayer$. Each line is the shape a real card raises; a form the server does not run yet is pinned to its
// exact reason so the gap cannot change silently.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &trigger, const QString &svar = QStringLiteral("DB$ Draw | NumCards$ 1"))
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(trigger));
    face.svars.insert(QStringLiteral("TrigDraw"), svar);
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const QString &trigger)
{
    return reasonsOf(trigger).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace

// ---------------------------------------------------------------- OptionalDecider (Brood Sliver, Edric, Spymaster
// of Trest, Gix, Yawgmoth Praetor, Synapse Sliver, Undercity Reaches)
// The decider is the controller of the card the damage event is about, read by the same shared reader
// (eventparams::readOptionalDecider) ChangesZone uses in part 1.

TEST(T8_227TriggerPlayers, DamageDoneOptionalDeciderReadsTheTriggeredCardController)
{
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "Execute$ TrigDraw | OptionalDecider$ TriggeredCardController");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredCardController);
}

TEST(T8_227TriggerPlayers, DamageDoneOptionalDeciderReadsTheTriggeredSourceController)
{
    // Brood Sliver, Synapse Sliver, Edric, Gix, Undercity Reaches: "its controller may ...", the controller of the
    // damage source.
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player | "
                                        "Execute$ TrigDraw | OptionalDecider$ TriggeredSourceController");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::TriggeredSourceController);
}

TEST(T8_227TriggerPlayers, DamageDoneOptionalDeciderYouStaysTheWatcher)
{
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "Execute$ TrigDraw | OptionalDecider$ You");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(spec.optional);
    EXPECT_EQ(spec.optionalDecider, TriggerSpec::TriggerPlayer::Watcher);
}

TEST(T8_227TriggerPlayers, DamageDoneOptionalDeciderOtherPlayersStayManual)
{
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "Execute$ TrigDraw | OptionalDecider$ Opponent");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:DamageDone.OptionalDecider"});
}

// ---------------------------------------------------------------- CheckDefinedPlayer (Servant of the Stinger)
// A per-turn fact the turn history already keeps for Commander's crime rule (CR 700.13): the shared gate
// (serverrules::phaseGateHolds) judges it from the watcher's controller's side.

TEST(T8_227TriggerPlayers, DamageDoneCheckDefinedPlayerReadsCommittedCrime)
{
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "CheckDefinedPlayer$ You.committedCrimeThisTurn | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    EXPECT_EQ(TriggerSpec::parse(ScriptAbility::parse(line)).designation,
              TriggerSpec::DesignationCondition::YouCommittedCrimeThisTurn);
}

TEST(T8_227TriggerPlayers, CheckDefinedPlayerOtherConditionsStayManual)
{
    // A remembered player's counters are not a designation the gate can judge.
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "CheckDefinedPlayer$ Player.IsRemembered+counters_EQ0_Contract | "
                                        "Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:DamageDone.CheckDefinedPlayer"});
}

// ---------------------------------------------------------------- ValidPlayer (Curse of Vengeance, Ramses,
// Assassin Lord, Wedding Ring)
// The Phase-only player words (monarch, enchanted, remembered) are shared now (eventparams::playerFilter), judged
// from the event player's facts. A form the event does not describe accepts nothing, never a guess.

TEST(T8_227TriggerPlayers, LosesGameValidPlayerReadsRememberedPlayer)
{
    const QString line = QStringLiteral("Mode$ LosesGame | ValidPlayer$ Player.IsRemembered | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Remembered);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LosesGame);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsRemembered = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.subjectIsRemembered = false;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T8_227TriggerPlayers, LosesGameValidPlayerReadsEnchantedPlayer)
{
    const QString line = QStringLiteral("Mode$ LosesGame | ValidPlayer$ Player.EnchantedBy | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::EnchantedPlayer);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LosesGame);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsEnchantedPlayer = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.subjectIsEnchantedPlayer = false;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T8_227TriggerPlayers, LosesGameValidPlayerReadsAttackedThisTurnBy)
{
    // Ramses, Assassin Lord: "another player who was attacked this turn by an Assassin you control".
    const QString line = QStringLiteral("Mode$ LosesGame | ValidPlayer$ Player.Other+wasAttackedThisTurnBy "
                                        "Assassin.YouCtrl | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_EQ(spec.playerAttackedBy.source, QStringLiteral("Assassin.YouCtrl"));
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::LosesGame);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    CardFacts assassin;
    assassin.typesKnown = true;
    assassin.types = {QStringLiteral("Creature"), QStringLiteral("Assassin")};
    assassin.youControl = true;
    assassin.attacking = true;
    context.subjectAttackersThisTurn = {assassin};
    EXPECT_TRUE(rule->matches(spec, context));
    // A creature of another type attacking the loser is not the qualifier.
    context.subjectAttackersThisTurn.first().types = {QStringLiteral("Creature"), QStringLiteral("Bear")};
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T8_227TriggerPlayers, PhaseMonarchPlayerStillMatchesFromTheSharedReader)
{
    const QString line =
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.isMonarch | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::Monarch);
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Phase);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.phase = 1;
    context.turnPlayerIsMonarch = true;
    EXPECT_TRUE(rule->matches(spec, context));
    context.turnPlayerIsMonarch = false;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(T8_227TriggerPlayers, WeddingRingControlsQualifierIsShared)
{
    // "an opponent who is the active player and controls an artifact named Wedding Ring": the controls<Type>...
    // qualifier is judged against the event player's board facts.
    const QString line = QStringLiteral("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+controlsArtifact.named"
                                        "Wedding Ring | Execute$ TrigDraw");
    EXPECT_TRUE(supported(line)) << joined(reasonsOf(line));
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(line));
    EXPECT_FALSE(spec.playerControls.source.isEmpty());
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Drawn);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.subjectIsTurnPlayer = true;
    CardFacts ring;
    ring.nameKnown = true;
    ring.name = QStringLiteral("Wedding Ring");
    ring.typesKnown = true;
    ring.types = {QStringLiteral("Artifact")};
    context.subjectControlled = {ring};
    EXPECT_TRUE(rule->matches(spec, context));
    // A board without it, or no board facts at all, never matches.
    context.subjectControlled.clear();
    EXPECT_FALSE(rule->matches(spec, context));
}
