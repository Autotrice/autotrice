// OPP-NON-TRIGGERED-TARGET: `ValidPlayers$ OppNonTriggeredTarget` ("each other opponent") on a damage trigger.
// Made-up Forge-syntax cards; no card names are special-cased.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kReason = QStringLiteral("defined:DamageAll.OppNonTriggeredTarget");

bool refused(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromUtf8(script)).faces.value(0));
    for (const AbilitySupport &a : s.abilities) {
        if (a.reasons.contains(kReason)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(OppNonTriggeredTargetTest, ParsesButIsNotASingleTriggeredPlayer)
{
    const PlayerSpec spec = PlayerSpec::parse("OppNonTriggeredTarget");
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::OppNonTriggeredTarget);
    EXPECT_FALSE(spec.usesTriggered());
}

TEST(OppNonTriggeredTargetTest, SupportedWhenTheTriggerRecordsTheDamagedPlayer)
{
    EXPECT_FALSE(refused("Name:Test Hydra\nManaCost:3 G\nTypes:Creature Hydra\nPT:3/3\n"
                         "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                         "Execute$ TrigDmg | TriggerZones$ Battlefield\n"
                         "SVar:TrigDmg:DB$ DamageAll | ValidPlayers$ OppNonTriggeredTarget | NumDmg$ 2\n"));
}

TEST(OppNonTriggeredTargetTest, RefusedWithNoTriggerScope)
{
    EXPECT_TRUE(refused("Name:Test Burst\nManaCost:2 R\nTypes:Sorcery\n"
                        "A:SP$ DamageAll | ValidPlayers$ OppNonTriggeredTarget | NumDmg$ 2\n"));
}

TEST(OppNonTriggeredTargetTest, RefusedWhenTheTriggerMayHitACreature)
{
    EXPECT_TRUE(refused("Name:Test Brute\nManaCost:3 G\nTypes:Creature Hydra\nPT:3/3\n"
                        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | CombatDamage$ True | "
                        "Execute$ TrigDmg | TriggerZones$ Battlefield\n"
                        "SVar:TrigDmg:DB$ DamageAll | ValidPlayers$ OppNonTriggeredTarget | NumDmg$ 2\n"));
}
