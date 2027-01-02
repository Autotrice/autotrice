// `ControlledBy` / `OwnedBy` read the player words a trigger, a remembered card or a reflexive
// trigger supplies. Facts and scripts are made up.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}

ValidSelector parsed(const char *text)
{
    const ValidSelector s = ValidSelector::parse(QString::fromLatin1(text));
    EXPECT_TRUE(s.isSupported()) << text;
    return s;
}
} // namespace

TEST(T8400ControlledBy, TriggeredAttackingPlayerReadsTheAttackersController)
{
    const ValidSelector s = parsed("Creature.attackingYou+ControlledBy TriggeredAttackingPlayer");
    CardFacts f = creature();
    f.attacking = true;
    f.attackingYou = true;
    f.attackingYouKnown = true;
    EXPECT_EQ(s.matches(f), Match::Unknown); // no attacker supplied: never a guess
    f.triggeredAttackerKnown = true;
    f.controlledByTriggeredAttacker = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.controlledByTriggeredAttacker = false;
    EXPECT_EQ(s.matches(f), Match::No);
}

TEST(T8400ControlledBy, RememberedControllerReadsTheRememberedCardsController)
{
    const ValidSelector s = parsed("Creature.ControlledBy RememberedController+!IsRemembered");
    CardFacts f = creature();
    f.rememberedKnown = true;
    f.isRemembered = false;
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.rememberedControllerKnown = true;
    f.controlledByRememberedController = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.controlledByRememberedController = false;
    EXPECT_EQ(s.matches(f), Match::No);
}

TEST(T8400ControlledBy, TriggeredTargetStillReadsTheDamagedPlayer)
{
    const ValidSelector s = parsed("Artifact.ControlledBy TriggeredTarget");
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Artifact")};
    f.triggeredTargetKnown = true;
    f.controlledByTriggeredTarget = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
}

TEST(T8400OwnedBy, SpawnerFormsReadTheSpawnersPlayersNotTheTriggersOwn)
{
    CardFacts f = creature();
    f.ownerKnown = true;
    f.ownerId = 2;
    f.mutableCold().ownedBy.triggeredTarget = 3; // the trigger's own target must not be read for a Spawner> form
    f.mutableCold().ownedBy.spawnerTarget = 2;
    f.mutableCold().ownedBy.spawnerDefender = 1;
    f.mutableCold().ownedBy.spawnerPlayer = 2;
    EXPECT_EQ(parsed("Card.nonLand+OwnedBy Spawner>TriggeredTarget").matches(f), Match::Yes);
    EXPECT_EQ(parsed("Card.OwnedBy Spawner>TriggeredDefendingPlayer").matches(f), Match::No);
    EXPECT_EQ(parsed("Card.OwnedBy Spawner>TriggeredPlayer").matches(f), Match::Yes);
    f.mutableCold().ownedBy.spawnerTarget = -1; // not inside a reflexive trigger
    EXPECT_EQ(parsed("Card.OwnedBy Spawner>TriggeredTarget").matches(f), Match::Unknown);
    // the plain form still reads the trigger's own player
    EXPECT_EQ(parsed("Card.OwnedBy TriggeredTarget").matches(f), Match::No);
}

TEST(T8400GainControl, AllValidMayNameTheTriggeredPlayersPermanents)
{
    const ControlSpec spec = ControlSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ GainControl | AllValid$ Artifact.ControlledBy TriggeredTarget | "
                                            "NewController$ You")));
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(", ").toStdString();
}

TEST(T8400GainControl, OtherTriggeredWordsStayRefused)
{
    const ControlSpec spec = ControlSpec::parse(ScriptAbility::parse(
        QStringLiteral("DB$ GainControl | AllValid$ Creature.sharesCreatureTypeWith TriggeredCard | "
                       "NewController$ You")));
    EXPECT_FALSE(spec.reasons.isEmpty());
}
