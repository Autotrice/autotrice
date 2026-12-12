// MoveCounter between two targets (`TargetMin$ 2 | TargetMax$ 2`): the first target gives, the second gets.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(MoveCounterTargets, TwoTargetFormIsSupported)
{
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ MoveCounter | Cost$ 4 W | ValidTgts$ Permanent.YouCtrl | "
                                                    "TargetMin$ 2 | TargetMax$ 2 | CounterType$ Any | CounterNum$ Any")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ MoveCounter | Cost$ T | ValidTgts$ Creature | TargetMin$ 2 | "
                                                    "TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ 1")),
              QStringList{});
}

TEST(MoveCounterTargets, OtherShapesStayManual)
{
    // One target and no Source$/Defined$.
    EXPECT_TRUE(
        checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1"))
            .contains(QStringLiteral("targets:MoveCounter")));
    // Two targets plus a Source$ is ambiguous.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | Source$ ParentTarget | ValidTgts$ Creature | "
                                                      "TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1"))
                    .contains(QStringLiteral("defined:MoveCounter.Source.ParentTarget")));
    // A range of targets is not two exact ones.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ MoveCounter | ValidTgts$ Creature | TargetMin$ 1 | "
                                                      "TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ 1"))
                    .contains(QStringLiteral("targets:MoveCounter")));
}
