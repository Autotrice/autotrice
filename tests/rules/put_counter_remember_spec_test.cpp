// PutCounter | RememberPut$ / RememberCards$ True and PowerUp$ True on an activated PutCounter.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(PutCounterRemember, PermanentFormsAreSupported)
{
    for (const char *line :
         {"DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True",
          "DB$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | RememberCards$ True",
          "DB$ PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | RememberCards$ True"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << line;
    }
}

TEST(PutCounterRemember, PlayerCountersRememberThePlayers)
{
    // #2942: the players who got the counters are remembered.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ You | CounterType$ ENERGY | "
                                                    "CounterNum$ 2 | RememberPut$ True")),
              QStringList{});
}

TEST(PutCounterRemember, OtherFormsStayManual)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                                                      "RememberPut$ Foo"))
                    .contains(QStringLiteral("param:PutCounter.RememberPut")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ You | CounterType$ ENERGY | "
                                                      "CounterNum$ 2 | RememberPut$ Foo"))
                    .contains(QStringLiteral("param:PutCounter.RememberPut")));
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ PutCounter | Defined$ Self | Adapt$ 2 | RememberPut$ True"))
                     .isEmpty());
}

TEST(PutCounterRemember, PowerUpOnAnActivatedPutCounterIsSupported)
{
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ PutCounter | Cost$ 5 U | Defined$ Self | CounterType$ P1P1 | "
                                                    "CounterNum$ 3 | PowerUp$ True")),
              QStringList{});
}

TEST(PutCounterRemember, OptionalRememberIsSupported)
{
    // automated by #1947: a declined Optional$ producer leaves a known, empty remembered list
    for (const char *key : {"RememberPut", "RememberCards"}) {
        const QString line =
            QStringLiteral(
                "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Optional$ True | %1$ True")
                .arg(QLatin1String(key));
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << key;
    }
}
