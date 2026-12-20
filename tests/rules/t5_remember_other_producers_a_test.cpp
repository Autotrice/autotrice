// t5a-remember-other-producers-a: RememberAmount on the counter APIs, RememberPumped on Pump/PumpAll and the
// RememberTokens tail of CopyPermanent. The remembered memory is read by later links (Count$RememberedNumber,
// Count$RememberedSize, Defined$ Remembered).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AbilitySupport abilitySupport(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.isEmpty() ? AbilitySupport() : s.abilities[0];
}

bool supported(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).supported;
}

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T5RememberOtherProducersA, PutCounterRemembersTheAmount)
{
    EXPECT_TRUE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberAmount$ True"));
    // The later link reads the remembered number.
    EXPECT_TRUE(supported(
        "PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberAmount$ True | SubAbility$ DBDraw",
        "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber"));
    // Only a flag: anything but True/False is not read.
    EXPECT_FALSE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberAmount$ Maybe"));
    EXPECT_TRUE(reasons("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | RememberAmount$ Maybe")
                    .contains(QStringLiteral("param:PutCounter.RememberAmount")));
}

TEST(T5RememberOtherProducersA, PutCounterRemembersWhatItPutWithOptional)
{
    // A declined "may" adds nothing, but the memory after it is known either way.
    EXPECT_TRUE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | "
                          "Optional$ True | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ 1"));
    EXPECT_TRUE(supported("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True | "
                          "Optional$ True | SubAbility$ DBDraw",
                          "SVar:DBDraw:DB$ Draw | NumCards$ X\nSVar:X:Count$RememberedNumber"));
}

TEST(T5RememberOtherProducersA, PutCounterAllRemembersTheAmount)
{
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                          "RememberAmount$ True"));
    EXPECT_TRUE(supported(
        "PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True | "
        "SubAbility$ DBDraw",
        "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionCheckSVar$ X | ConditionSVarCompare$ GE2\n"
        "SVar:X:Count$RememberedNumber"));
}

TEST(T5RememberOtherProducersA, RemoveCounterRemembersTheAmount)
{
    EXPECT_TRUE(supported("RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True"));
    EXPECT_TRUE(supported("RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True | "
                          "SubAbility$ DBGain",
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$RememberedNumber"));
    // The pick forms the counter-pick family resolves.
    EXPECT_TRUE(
        supported("RemoveCounter | ValidTgts$ Permanent | CounterType$ All | CounterNum$ All | RememberAmount$ True"));
    EXPECT_FALSE(
        supported("RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ Maybe"));
    EXPECT_TRUE(reasons("RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ Maybe")
                    .contains(QStringLiteral("param:RemoveCounter.RememberAmount")));
    // One remembered number: RememberRemoved and RememberAmount together would overwrite each other.
    EXPECT_FALSE(supported("RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberAmount$ True | "
                           "RememberRemoved$ True"));
}

TEST(T5RememberOtherProducersA, PumpRemembersWhatItPumped)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | RememberPumped$ True"));
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | RememberPumped$ True | SubAbility$ DBGain",
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$RememberedSize"));
    EXPECT_TRUE(supported("PumpAll | ValidCards$ Creature.YouCtrl | NumDef$ +1 | RememberPumped$ True"));
    EXPECT_FALSE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | RememberPumped$ Maybe"));
    EXPECT_TRUE(reasons("Pump | ValidTgts$ Creature | NumAtt$ +1 | RememberPumped$ Maybe")
                    .contains(QStringLiteral("param:Pump.RememberPumped")));
}

TEST(T5RememberOtherProducersA, CopyPermanentRememberTokensTail)
{
    // Counters on the new tokens are planned through the token group.
    EXPECT_TRUE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | RememberTokens$ True | SubAbility$ DBPut",
                          "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1"));
    // A reader the resolver cannot plan against the not-yet-made tokens stays manual.
    EXPECT_FALSE(supported("CopyPermanent | ValidTgts$ Creature.YouCtrl | RememberTokens$ True | SubAbility$ DBExile",
                           "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                           "Destination$ Exile"));
}

TEST(T5RememberOtherProducersA, ControlChangesRememberTheirSubjects)
{
    // GainControl RememberControlled$: a later link reads the permanents whose control changed.
    EXPECT_TRUE(supported("GainControl | ValidTgts$ Permanent | RememberControlled$ True"));
    EXPECT_TRUE(supported("GainControl | ValidTgts$ Permanent | RememberControlled$ True | SubAbility$ DBUntap",
                          "SVar:DBUntap:DB$ Untap | Defined$ Remembered"));
    // ExchangeControl RememberExchanged$: both permanents that swapped controllers.
    EXPECT_TRUE(supported("ExchangeControl | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                          "TargetsWithDifferentControllers$ True | RememberExchanged$ True"));
}

TEST(T5RememberOtherProducersA, RememberAmountOutsideTheCounterAndPumpFamiliesStaysManual)
{
    // Damage totals are not remembered by the server.
    EXPECT_FALSE(supported("DealDamage | Defined$ Opponent | NumDmg$ 1 | RememberAmount$ True"));
    EXPECT_TRUE(reasons("DealDamage | Defined$ Opponent | NumDmg$ 1 | RememberAmount$ True")
                    .contains(QStringLiteral("param:DealDamage.RememberAmount")));
    // The mana spent to pay a cost is not kept.
    EXPECT_FALSE(
        supported("PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | RememberCostMana$ True"));
    EXPECT_TRUE(reasons("PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | RememberCostMana$ True")
                    .contains(QStringLiteral("param:PutCounter.RememberCostMana")));
}
