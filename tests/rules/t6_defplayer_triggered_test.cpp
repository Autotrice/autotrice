// T6-DEFPLAYER-TRIGGERED (second pass): the ActivatedAbility event supplies the activator and the
// source card's controller, combat damage supplies the attacking player, a GainControl's
// NewController reads the recorded source controller, and a reflexive trigger's chain keeps the
// spawner's record. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

const char *kAbilityCast = "Mode$ AbilityCast | ValidActivatingPlayer$ Player | ValidSA$ SpellAbility.!ManaAbility | "
                           "Execute$ Trig";
const char *kExhaust = "Mode$ AbilityCast | ValidActivatingPlayer$ Player | ValidSA$ Activated.Exhaust | Execute$ Trig";
const char *kCombatDamageToYou =
    "Mode$ DamageDoneOnce | CombatDamage$ True | ValidSource$ Creature.OppCtrl | ValidTarget$ You | Execute$ Trig";
const char *kCombatDamageToSelf =
    "Mode$ DamageDoneOnce | CombatDamage$ True | ValidSource$ Creature | ValidTarget$ Card.Self | Execute$ Trig";
const char *kDamageToSelf = "Mode$ DamageDoneOnce | ValidSource$ Creature | ValidTarget$ Card.Self | Execute$ Trig";
const char *kBecomesTarget = "Mode$ BecomesTarget | ValidTarget$ Card.Self | Execute$ Trig";
const char *kDamageToPlayer = "Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigImm";

AbilitySupport check(const char *trigger, const char *link)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(trigger)));
    face.svars.insert("Trig", QString::fromLatin1(link));
    return checkSupport(face).abilities[0];
}

/// A trigger whose Execute$ names a link that starts a reflexive trigger, whose own Execute$ is @p reflex.
AbilitySupport checkReflex(const char *trigger, const char *reflex)
{
    CardFace face;
    face.triggers.append(ScriptAbility::parse(QString::fromLatin1(trigger)));
    face.svars.insert("TrigImm", QStringLiteral("DB$ ImmediateTrigger | Execute$ TrigReflex"));
    face.svars.insert("TrigReflex", QString::fromLatin1(reflex));
    return checkSupport(face).abilities[0];
}

bool refusedWith(const AbilitySupport &s, const char *reason)
{
    return s.reasons.contains(QString::fromLatin1(reason));
}

} // namespace

TEST(DefPlayerTriggered2, AbilityCastSuppliesActivatorAndSourceController)
{
    // Burning-Tree Shaman / Harsh Mentor: the activator is the player who put the ability on the stack.
    EXPECT_TRUE(check(kAbilityCast, "DB$ DealDamage | Defined$ TriggeredActivator | NumDmg$ 1").supported);
    // Artifact Possession / Haunting Wind: only a permanent's controller activates its ability.
    EXPECT_TRUE(check(kAbilityCast, "DB$ DealDamage | Defined$ TriggeredCardController | NumDmg$ 2").supported);
    // An exhaust ability is activated by the same player.
    EXPECT_TRUE(check(kExhaust, "DB$ LoseLife | Defined$ TriggeredActivator | LifeAmount$ 1").supported);
    // The event names no defending player, so that form stays manual.
    EXPECT_TRUE(refusedWith(check(kAbilityCast, "DB$ DealDamage | Defined$ TriggeredDefendingPlayer | NumDmg$ 1"),
                            "defined:DealDamage.TriggeredDefendingPlayer"));
}

TEST(DefPlayerTriggered2, CombatDamageSuppliesAttackingPlayer)
{
    // Norn's Decree: combat damage to a player comes from an attacker, whose controller is the attacking player.
    EXPECT_TRUE(check(kCombatDamageToYou, "DB$ Poison | Defined$ TriggeredAttackingPlayer | Num$ 1").supported);
    // Combat damage to a card may come from a blocker; the server records the turn player either way (#3547).
    EXPECT_TRUE(check(kCombatDamageToSelf, "DB$ LoseLife | Defined$ AttackingPlayer | LifeAmount$ 1").supported);
    // Damage that need not be combat damage has no attacking player.
    EXPECT_TRUE(refusedWith(check(kDamageToSelf, "DB$ LoseLife | Defined$ AttackingPlayer | LifeAmount$ 1"),
                            "defined:LoseLife.AttackingPlayer"));
}

TEST(DefPlayerTriggered2, GainControlReadsTheRecordedSourceController)
{
    // Fractured Loyalty: the targeting spell's controller gains control of the enchanted creature.
    EXPECT_TRUE(check(kBecomesTarget,
                      "DB$ GainControl | Defined$ TriggeredTargetLKICopy | NewController$ TriggeredSourceController")
                    .supported);
}

TEST(DefPlayerTriggered2, ReflexiveTriggerKeepsTheSpawnerRecord)
{
    // Ezio Auditore da Firenze: the reflexive trigger's `Spawner>TriggeredTarget` is the spawner's target.
    EXPECT_TRUE(checkReflex(kDamageToPlayer, "DB$ LosesGame | Defined$ Spawner>TriggeredTarget").supported);
}

TEST(DefPlayerTriggered2, UnsuppliedFormsStillRefuse)
{
    // Nothing invents the blocker of an activated ability.
    EXPECT_TRUE(refusedWith(check(kAbilityCast, "DB$ LoseLife | Defined$ TriggeredBlockerController | LifeAmount$ 1"),
                            "defined:LoseLife.TriggeredBlockerController"));
    // The `Spawner>` prefix reads the spawner's record; it does not invent a target the trigger never had.
    EXPECT_TRUE(refusedWith(check(kAbilityCast, "DB$ LosesGame | Defined$ Spawner>TriggeredTarget"),
                            "defined:LosesGame.Spawner>TriggeredTarget"));
}
