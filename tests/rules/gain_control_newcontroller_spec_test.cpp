// GainControl NewController$ TriggeredPlayer / TriggeredSourceController / TriggeredTarget: supported only where the
// trigger's event fills the player. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supportedTrigger(const char *trigger, const char *svar)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nT:") + QString::fromLatin1(trigger) +
                         QStringLiteral(" | Execute$ TrigTake | TriggerZones$ Battlefield\nSVar:TrigTake:") +
                         QString::fromLatin1(svar) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool supportedSpell(const char *ability)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

const char *kPhase = "Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player";
const char *kDamage = "Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Player";
const char *kDamageCards = "Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card";
} // namespace

TEST(GainControlNewcontrollerSpecTest, TriggeredPlayerNeedsAPlayerTrigger)
{
    const char *take = "DB$ GainControl | Defined$ Self | NewController$ TriggeredPlayer";
    EXPECT_TRUE(supportedTrigger(kPhase, take));
    EXPECT_FALSE(supportedSpell("GainControl | ValidTgts$ Creature | NewController$ TriggeredPlayer"));
    EXPECT_FALSE(supportedTrigger("Mode$ Attacks | ValidCard$ Creature", take)); // fills no player
}

TEST(GainControlNewcontrollerSpecTest, TriggeredTargetNeedsDamageToAPlayer)
{
    const char *take = "DB$ GainControl | Defined$ Self | NewController$ TriggeredTarget";
    EXPECT_TRUE(supportedTrigger(kDamage, take));
    EXPECT_FALSE(supportedTrigger(kDamageCards, take)); // the damaged thing may be a permanent
    EXPECT_FALSE(supportedTrigger(kPhase, take));
}

TEST(GainControlNewcontrollerSpecTest, TriggeredSourceControllerNeedsADamageSource)
{
    const char *take = "DB$ GainControl | Defined$ Self | NewController$ TriggeredSourceController";
    EXPECT_TRUE(supportedTrigger(kDamage, take));
    EXPECT_FALSE(supportedTrigger(kPhase, take));
    EXPECT_FALSE(supportedSpell("GainControl | ValidTgts$ Creature | NewController$ TriggeredSourceController"));
}

TEST(GainControlNewcontrollerSpecTest, ContextPlayerFormsAreRead)
{
    // The seat to your right and the player with the most life are named by the shared PlayerSpec table.
    EXPECT_TRUE(supportedTrigger(kPhase, "DB$ GainControl | Defined$ Self | NewController$ NextPlayerToYourRight"));
    EXPECT_TRUE(supportedTrigger(kPhase, "DB$ GainControl | Defined$ Self | NewController$ Player.withMostLife"));
    EXPECT_TRUE(supportedTrigger(kPhase, "DB$ GainControl | Defined$ Self | NewController$ You"));
    // A property the table doesn't read stays manual.
    EXPECT_FALSE(supportedTrigger(kPhase, "DB$ GainControl | Defined$ Self | NewController$ Player.!MaxSpeed"));
}
