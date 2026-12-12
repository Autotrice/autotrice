// RemoveCounter | RememberRemoved$ True: the removed count is remembered for the later links.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(RemoveCounterRemember, FixedAndAllFormsAreSupported)
{
    for (const char *line : {"DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ True",
                             "DB$ RemoveCounter | CounterType$ CHARGE | CounterNum$ All | RememberRemoved$ True",
                             "SP$ RemoveCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ All | "
                             "RememberRemoved$ True",
                             "DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ 2 | RememberRemoved$ True",
                             "DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ All | RememberRemoved$ True",
                             "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Any | RememberRemoved$ True",
                             "DB$ RemoveCounter | ValidTgts$ Creature | TargetMax$ 1 | CounterType$ P1P1 | CounterNum$ 2 | "
                             "RememberRemoved$ True"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << line;
    }
}

TEST(RemoveCounterRemember, OtherFormsStayManual)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | "
                                                      "CounterNum$ 1 | RememberRemoved$ Foo"))
                    .contains(QStringLiteral("param:RemoveCounter.RememberRemoved")));
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | "
                                                      "CounterNum$ 1 | Optional$ True | RememberRemoved$ True"))
                    .contains(QStringLiteral("param:RemoveCounter.RememberRemoved-with-Optional")));
}

TEST(RemoveCounterRemember, MultiTargetIsRefusedForEveryAmountForm)
{
    for (const char *amount : {"1", "2", "All", "Any"}) {
        const QString line = QStringLiteral("SP$ RemoveCounter | ValidTgts$ Creature | TargetMax$ 2 | CounterType$ P1P1 | "
                                            "CounterNum$ %1 | RememberRemoved$ True")
                                 .arg(QLatin1String(amount));
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line)).contains(QStringLiteral("param:RemoveCounter.TargetMax")))
            << qPrintable(line);
    }
}

TEST(RemoveCounterRemember, FalseStaysWithTheBuiltInTable)
{
    // `False` stays with the built-in table, which does not know the param: still manual (as before).
    const QStringList reasons = checkAbilityLink(ScriptAbility::parse(
        "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberRemoved$ False"));
    EXPECT_FALSE(reasons.isEmpty());
    // Without the param it is the plain automated form, and multi-target stays with the built-in.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ RemoveCounter | ValidTgts$ Creature | TargetMax$ 2 | "
                                                    "CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
}

TEST(RemoveCounterRemember, InvalidValueIsRefusedCleanly)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | "
                                                      "CounterNum$ 1 | RememberRemoved$ Maybe"))
                    .contains(QStringLiteral("param:RemoveCounter.RememberRemoved")));
}
