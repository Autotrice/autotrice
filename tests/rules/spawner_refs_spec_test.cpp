// A5: Effects that refer to the player who started them: `ControlledBy Spawner>...` in a reflexive trigger's Execute.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
/// A creature whose damage trigger spawns a reflexive trigger running @p executeLine.
bool faceSupported(const char *trigger, const char *executeLine)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + QString::fromLatin1(trigger) +
        QLatin1Char('\n') +
        QStringLiteral("SVar:TrigImm:AB$ ImmediateTrigger | Cost$ Discard<1/Card> | Execute$ TrigRun\n") +
        QStringLiteral("SVar:TrigRun:") + QString::fromLatin1(executeLine) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.isEmpty()) {
        return false;
    }
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return true;
}

const char *kDamage = "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                      "Execute$ TrigImm";
const char *kAttacks = "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigImm";

CardFacts permanent()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {"Creature"};
    return f;
}
} // namespace

TEST(SpawnerRefsSpecTest, SelectorParses)
{
    for (const char *s :
         {"Creature.ControlledBy Spawner>TriggeredTarget", "Creature.ControlledBy Spawner>TriggeredDefendingPlayer",
          "Land.nonBasic+ControlledBy Spawner>TriggeredDefendingPlayer",
          "Creature.ControlledBy Spawner>TriggeredPlayer"}) {
        EXPECT_TRUE(ValidSelector::parse(QString::fromLatin1(s)).isSupported()) << s;
    }
    EXPECT_FALSE(ValidSelector::parse("Creature.ControlledBy Spawner>Bogus").isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.ControlledBy Spawner").isSupported());
}

TEST(SpawnerRefsSpecTest, SelectorAnswersOnlyWhenTheSpawnerIsKnown)
{
    const ValidSelector s = ValidSelector::parse("Creature.ControlledBy Spawner>TriggeredTarget");
    CardFacts f = permanent();
    EXPECT_EQ(s.matches(f), Match::Unknown);
    // The plain Triggered* knowledge does not stand in for the spawner's.
    f.triggeredTargetKnown = true;
    f.controlledByTriggeredTarget = true;
    EXPECT_EQ(s.matches(f), Match::Unknown);
    f.spawnerTargetKnown = true;
    f.controlledBySpawnerTarget = true;
    EXPECT_EQ(s.matches(f), Match::Yes);
    f.controlledBySpawnerTarget = false;
    EXPECT_EQ(s.matches(f), Match::No);
}

TEST(SpawnerRefsSpecTest, DefenderAndPlayerForms)
{
    CardFacts f = permanent();
    const ValidSelector d = ValidSelector::parse("Creature.ControlledBy Spawner>TriggeredDefendingPlayer");
    EXPECT_EQ(d.matches(f), Match::Unknown);
    f.spawnerDefenderKnown = true;
    f.controlledBySpawnerDefender = true;
    EXPECT_EQ(d.matches(f), Match::Yes);
    const ValidSelector p = ValidSelector::parse("Creature.ControlledBy Spawner>TriggeredPlayer");
    EXPECT_EQ(p.matches(f), Match::Unknown);
    f.spawnerPlayerKnown = true;
    EXPECT_EQ(p.matches(f), Match::No);
}

TEST(SpawnerRefsSpecTest, ReflexiveDestroyOfTheDamagedPlayersPermanentIsSupported)
{
    EXPECT_TRUE(faceSupported(kDamage, "DB$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>TriggeredTarget,"
                                       "Planeswalker.ControlledBy Spawner>TriggeredTarget"));
}

TEST(SpawnerRefsSpecTest, ReflexiveDestroyOfTheDefendersPermanentIsSupported)
{
    EXPECT_TRUE(faceSupported(kAttacks, "DB$ Destroy | ValidTgts$ Land.nonBasic+ControlledBy Spawner>"
                                        "TriggeredDefendingPlayer"));
}

TEST(SpawnerRefsSpecTest, UnknownSpawnerFormStaysManual)
{
    EXPECT_FALSE(faceSupported(kDamage, "DB$ Destroy | ValidTgts$ Creature.ControlledBy Spawner>Bogus"));
}
