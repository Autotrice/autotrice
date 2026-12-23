// MoveCounter forms (W23-4): `CounterType$ All` and `CounterNum$ All`, `Source$ ParentTarget`, the triggering permanent
// as the receiver, and `TargetsWithSameController$ True` on the two-target form. The support side only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line)
{
    TriggerScope scope;
    scope.hasTriggeredCard = true;
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, nullptr, scope);
}
} // namespace

TEST(MoveCounterForms, AllCountersOfOneKindOrEveryKindAreSupported)
{
    EXPECT_EQ(reasonsOf("SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ All | "
                        "CounterNum$ All"),
              QStringList{});
    EXPECT_EQ(reasonsOf("SP$ MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1 | "
                        "CounterNum$ All"),
              QStringList{});
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ All | CounterNum$ All"),
              QStringList{});
}

TEST(MoveCounterForms, AllNeedsAKindOrAll)
{
    // "all" of "any kind" has no meaning the server can read.
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ Any | CounterNum$ All")
                    .contains(QStringLiteral("counter:MoveCounter.type")));
    // CounterType$ All with a number stays manual.
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidTgts$ Creature | CounterType$ All | CounterNum$ 1")
                    .contains(QStringLiteral("counter:MoveCounter.type")));
}

TEST(MoveCounterForms, ParentTargetGivesAndThisTargetGets)
{
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | CounterType$ P1P1 | "
                        "CounterNum$ All"),
              QStringList{});
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature.YouCtrl | CounterType$ Any | "
                        "CounterNum$ 1"),
              QStringList{});
    // No target of its own, two targets, or a Defined$ besides: stays manual.
    EXPECT_FALSE(reasonsOf("DB$ MoveCounter | Source$ ParentTarget | CounterType$ P1P1").isEmpty());
    EXPECT_TRUE(
        reasonsOf("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                  "CounterType$ P1P1")
            .contains(QStringLiteral("defined:MoveCounter.Source.ParentTarget")));
    EXPECT_FALSE(
        reasonsOf("DB$ MoveCounter | Source$ ParentTarget | Defined$ Self | ValidTgts$ Creature | CounterType$ P1P1")
            .isEmpty());
}

TEST(MoveCounterForms, TheTriggeringPermanentAsReceiverNeedsSourceSelf)
{
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | Source$ Self | Defined$ TriggeredCardLKICopy | CounterType$ LOYALTY"),
              QStringList{});
    EXPECT_FALSE(reasonsOf("DB$ MoveCounter | Defined$ TriggeredCardLKICopy | CounterType$ P1P1").isEmpty());
}

TEST(MoveCounterForms, TargetsWithSameControllerOnlyOnTheTwoTargetForm)
{
    EXPECT_EQ(reasonsOf("AB$ MoveCounter | Cost$ 1 G | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                        "TargetsWithSameController$ True | CounterType$ P1P1 | CounterNum$ 1"),
              QStringList{});
    EXPECT_FALSE(reasonsOf("AB$ MoveCounter | Cost$ 1 G | ValidTgts$ Creature | Source$ Self | "
                           "TargetsWithSameController$ True | CounterType$ P1P1 | CounterNum$ 1")
                     .contains(QStringLiteral("param:MoveCounter.TargetsWithSameController")));
    EXPECT_TRUE(reasonsOf("AB$ MoveCounter | Cost$ 1 G | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | "
                          "TargetsWithSameController$ False | CounterType$ P1P1 | CounterNum$ 1")
                    .contains(QStringLiteral("param:MoveCounter.TargetsWithSameController")));
}

TEST(MoveCounterForms, ManyGiversOrReceiversStayManual)
{
    // ValidSource$ with Defined$ Self, one fixed kind and CounterNum$ All is automated (#2651); a number per giver,
    // several kinds or another receiver stays manual.
    EXPECT_EQ(reasonsOf("DB$ MoveCounter | ValidSource$ Creature.YouCtrl | Defined$ Self | CounterType$ P1P1 | "
                        "CounterNum$ All"),
              QStringList{});
    for (const char *line :
         {"DB$ MoveCounter | ValidSource$ Creature.YouCtrl | Defined$ Self | CounterType$ P1P1 | "
          "CounterNum$ 1",
          "DB$ MoveCounter | ValidSource$ Creature.YouCtrl | Defined$ Self | CounterType$ All | "
          "CounterNum$ All",
          "DB$ MoveCounter | ValidSource$ Creature.YouCtrl | Defined$ Enchanted | CounterType$ P1P1 | "
          "CounterNum$ All"}) {
        EXPECT_TRUE(reasonsOf(line).contains(QStringLiteral("targets:MoveCounter"))) << line;
    }
    // ValidDefined$ with Source$ Self and one fixed kind is automated (the player splits the counters); other
    // shapes of it stay manual.
    EXPECT_TRUE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidDefined$ Creature.Other | CounterType$ P1P1 | "
                          "CounterNum$ Any")
                    .isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ MoveCounter | Source$ Self | ValidDefined$ Creature.Other | CounterType$ Any | "
                           "CounterNum$ Any")
                     .isEmpty());
    EXPECT_FALSE(
        reasonsOf("DB$ MoveCounter | ValidDefined$ Creature.Other | CounterType$ P1P1 | CounterNum$ Any").isEmpty());
}
