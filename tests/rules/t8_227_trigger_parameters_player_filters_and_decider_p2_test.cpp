// t8-227 part 2: trigger-level parameters that name a player or decide a may: OptionalDecider$, CheckDefinedPlayer$
// and ValidPlayer$. Each line is the shape a real card raises; a form the server does not run yet is pinned to its
// exact reason so the gap cannot change silently.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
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
    // A type count is not a designation the gate can judge.
    const QString line = QStringLiteral("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | "
                                        "CheckDefinedPlayer$ Player.withMostTypeWizardOnly | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:DamageDone.CheckDefinedPlayer"});
}

// ---------------------------------------------------------------- ValidPlayer (Curse of Vengeance, Ramses,
// Assassin Lord, Wedding Ring)
// The base words and the Active qualifier are shared already. These pin the forms that still need a fact the event
// does not carry, so the leftover list cannot drift.

TEST(T8_227TriggerPlayers, LosesGameValidPlayerBaseWordsAreShared)
{
    for (const char *who : {"You", "Opponent", "Player"}) {
        const QString line =
            QStringLiteral("Mode$ LosesGame | ValidPlayer$ %1 | Execute$ TrigDraw").arg(QLatin1String(who));
        EXPECT_TRUE(supported(line)) << who << " " << joined(reasonsOf(line));
    }
}

TEST(T8_227TriggerPlayers, WeddingRingPlayerQualifierStaysManual)
{
    // "an opponent who is the active player and controls an artifact named Wedding Ring": the controls<Type>.named
    // qualifier is a per-player gate hook the shared reader does not have yet.
    const QString weddingRing =
        QStringLiteral("Mode$ Drawn | ValidPlayer$ Player.Opponent+Active+controlsArtifact.namedWedding Ring | "
                       "Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(weddingRing), QStringList{"trigger-param:Drawn.ValidPlayer"});
}

TEST(T8_227TriggerPlayers, LosesGameRememberedPlayerStaysManual)
{
    // `Player.IsRemembered`: the losing player is one an effect remembered. LosesGame has no remembered-player fact.
    const QString line =
        QStringLiteral("Mode$ LosesGame | ValidPlayer$ Player.IsRemembered | Execute$ TrigDraw");
    EXPECT_EQ(reasonsOf(line), QStringList{"trigger-param:LosesGame.ValidPlayer"});
}
