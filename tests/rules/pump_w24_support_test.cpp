// W24: Pump/PumpAll durations UntilHostLeavesPlayOrEOT and UntilYourNextUpkeep, and PumpAll Double.
#include <gtest/gtest.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(PumpW24Support, NewDurationsAndPumpAllDouble)
{
    for (const char *line : {"SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilHostLeavesPlayOrEOT",
                             "SP$ PumpAll | ValidCards$ Creature | NumAtt$ 1 | Duration$ UntilYourNextUpkeep",
                             "SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ Double | NumDef$ Double",
                             "SP$ PumpAll | ValidCards$ Creature | KWChoice$ Flying,Deathtouch"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line), false, nullptr).isEmpty()) << line;
    }
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | Duration$ UntilNextEndStep"),
                     false, nullptr)
                     .isEmpty());
}
