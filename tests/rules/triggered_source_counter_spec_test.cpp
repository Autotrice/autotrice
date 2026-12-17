// PutCounter Defined$ TriggeredSource(LKICopy): read only where one object dealt a DamageDone trigger's damage.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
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
    // The RememberCards$ form is checked without the trigger's scope, so it is not read yet.
    EXPECT_FALSE(supported("DamageDone", QString(kPut) + " | RememberCards$ True"));
    EXPECT_FALSE(supported("DamageDoneOnce", kPut));
    // H10b: Destroy reads the damage source too (the resolver names it), but only with one source per offer.
    EXPECT_TRUE(supported("DamageDone", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    EXPECT_TRUE(supported("DamageDone", "DB$ Destroy | Defined$ TriggeredSource"));
    EXPECT_FALSE(supported("DamageDoneOnce", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    EXPECT_FALSE(supported("ChangesZone", "DB$ Destroy | Defined$ TriggeredSourceLKICopy"));
    EXPECT_FALSE(supported("DamageDone", "DB$ Pump | Defined$ TriggeredSourceLKICopy | NumAtt$ 1"));
}
