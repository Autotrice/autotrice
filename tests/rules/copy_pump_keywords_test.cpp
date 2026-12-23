// CopyPermanent PumpKeywords$ with AtEOT$: the tokens leave at the next end step, so the pump is applied as keywords on
// them.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(line), false, nullptr);
}
} // namespace

TEST(CopyPumpKeywords, WithAtEotIsSupported)
{
    EXPECT_TRUE(
        reasons("SP$ CopyPermanent | ValidTgts$ Creature.YouCtrl | PumpKeywords$ Haste | AtEOT$ Sacrifice").isEmpty());
    EXPECT_TRUE(reasons("AB$ CopyPermanent | Cost$ 7 | ValidTgts$ Artifact | PumpKeywords$ Haste | PumpDuration$ EOT | "
                        "AtEOT$ Exile")
                    .isEmpty());
}

TEST(CopyPumpKeywords, WithoutAtEot)
{
    // #2508: a pump with no PumpDuration$ is a permanent copy exception (the token has the keyword).
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Haste").isEmpty());
    // Haste until end of turn is supported without AtEOT$ (an end-of-turn buff); other keywords are not.
    EXPECT_TRUE(reasons("SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Haste | PumpDuration$ EOT").isEmpty());
    EXPECT_FALSE(
        reasons("SP$ CopyPermanent | ValidTgts$ Creature | PumpKeywords$ Flying | PumpDuration$ EOT").isEmpty());
    // A populate copies with no exceptions, so its pumped keywords stay manual: the handler refuses them (#2290).
    // Haste on a token that leaves at the next end step is the one it applies, as a buff (#2680).
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Haste | AtEOT$ Sacrifice").isEmpty());
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Flying | AtEOT$ Sacrifice")
                    .contains(QStringLiteral("copy:exceptions")));
    // Without the end-step duty the populate's Haste stays manual, even until end of turn (pumpIsHasteUntilEot is false
    // there).
    EXPECT_TRUE(reasons("DB$ CopyPermanent | Populate$ True | PumpKeywords$ Haste | PumpDuration$ EOT")
                    .contains(QStringLiteral("copy:exceptions")));
}
