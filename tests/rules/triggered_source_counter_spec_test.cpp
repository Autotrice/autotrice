// PutCounter Defined$ TriggeredSource(LKICopy): read only where one object dealt a DamageDone trigger's damage.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

static bool supported(const QString &mode, const QString &effect)
{
    CardFace f;
    f.triggers.append(ScriptAbility::parse("Mode$ " + mode +
                                           " | ValidSource$ Creature.YouCtrl | ValidTarget$ Player | "
                                           "TriggerZones$ Battlefield | Execute$ TrigPut"));
    f.svars.insert("TrigPut", effect);
    return checkSupport(f).abilities[0].supported;
}

static const char *kPut = "DB$ PutCounter | Defined$ TriggeredSourceLKICopy | CounterType$ P1P1 | CounterNum$ 1";

TEST(TriggeredSourceCounter, DamageDoneModes)
{
    EXPECT_TRUE(supported("DamageDone", kPut));
    EXPECT_TRUE(supported("DamageDealtOnce", kPut));
}

TEST(TriggeredSourceCounter, SeveralSourcesOrOtherApisStayManual)
{
    // RememberCards$ remembers the permanents the counters go on for the later links (counter_defined.cpp).
    EXPECT_TRUE(supported("DamageDone", QString(kPut) + " | RememberCards$ True"));
    EXPECT_FALSE(supported("DamageDoneOnce", kPut));
    // H10b: Destroy reads the damage source too (the resolver names it), but only with one source per offer.
    EXPECT_TRUE(supported("DamageDone", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    EXPECT_TRUE(supported("DamageDone", "DB$ Destroy | Defined$ TriggeredSource"));
    EXPECT_FALSE(supported("DamageDoneOnce", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    EXPECT_FALSE(supported("ChangesZone", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    // The shared defined-card path reads the damage source for other card effects too (definedresolver names it).
    EXPECT_TRUE(supported("DamageDone", "DB$ Pump | Defined$ TriggeredSourceLKICopy | NumAtt$ 1"));
}

// DR2b: TriggeredSourceController and the card form of TriggeredTarget.
static bool supportedTrigger(const QString &trigger, const QString &effect)
{
    CardFace f;
    f.triggers.append(ScriptAbility::parse(trigger + " | TriggerZones$ Battlefield | Execute$ TrigX"));
    f.svars.insert("TrigX", effect);
    return checkSupport(f).abilities[0].supported;
}

static const char *kDamage = "Mode$ DamageDone | ValidSource$ Creature | ValidTarget$ Card.Self";
static const char *kTargeted = "Mode$ BecomesTarget | ValidTarget$ Card.Self | ValidSource$ SpellAbility.OppCtrl";

TEST(TriggeredSourceCounter, SourceControllerPlayerFormParses)
{
    EXPECT_EQ(PlayerSpec::parse("TriggeredSourceController").kind, PlayerSpec::Kind::TriggeredSourceController);
    EXPECT_TRUE(PlayerSpec::parse("TriggeredSourceController").usesTriggered());
}

TEST(TriggeredSourceCounter, SourceControllerOnDamageAndBecomesTarget)
{
    const char *hit = "DB$ DealDamage | Defined$ TriggeredSourceController | NumDmg$ 2";
    EXPECT_TRUE(supportedTrigger(kDamage, hit));
    EXPECT_TRUE(supportedTrigger(kTargeted, hit));
    EXPECT_TRUE(supportedTrigger("Mode$ DamageDealtOnce | ValidSource$ Creature.YouCtrl | ValidTarget$ Player", hit));
    EXPECT_TRUE(supportedTrigger(kDamage, "DB$ LoseLife | Defined$ TriggeredSourceController | LifeAmount$ 1"));
    // DamageDoneOnce folds several sources into one offer, and other events name no source.
    EXPECT_FALSE(supportedTrigger("Mode$ DamageDoneOnce | ValidSource$ Creature | ValidTarget$ Card.Self", hit));
    EXPECT_FALSE(
        supportedTrigger("Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Graveyard", hit));
}

TEST(TriggeredSourceCounter, TriggeredTargetCardOnPumpAndPutCounter)
{
    const char *pump = "DB$ Pump | Defined$ TriggeredTarget | NumAtt$ 1";
    const char *put = "DB$ PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1 | CounterNum$ 1";
    for (const char *trigger : {kDamage, kTargeted}) {
        EXPECT_TRUE(supportedTrigger(trigger, pump)) << trigger;
        EXPECT_TRUE(supportedTrigger(trigger, put)) << trigger;
    }
    EXPECT_FALSE(
        supportedTrigger("Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Graveyard", put));
}
