// T8-717: `LoseControl$ EndOfCombat` on a single-permanent GainControl. The server end (the permanent goes back as the
// combat phase ends) is tested in gain_control_test.cpp; this file pins what the script reader accepts.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using rules::checkAbilityLink;
using rules::ControlSpec;
using rules::ScriptAbility;

TEST(T8_717Durations, EndOfCombatControlIsReadAsAnEndOfCombatDuration)
{
    const ControlSpec spec =
        ControlSpec::parse(ScriptAbility::parse("DB$ GainControl | Defined$ Self | LoseControl$ EndOfCombat"));
    EXPECT_TRUE(spec.endOfCombat);
    EXPECT_EQ(spec.duration, ControlSpec::Duration::UntilEndOfCombat);
    EXPECT_TRUE(spec.reasons.isEmpty());
}

TEST(T8_717Durations, EndOfCombatControlIsSupportedOnOnePermanent)
{
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ GainControl | Defined$ Self | NewController$ Opponent | "
                                                      "LoseControl$ EndOfCombat"))
                    .isEmpty());
}

TEST(T8_717Durations, MixedOrMassEndOfCombatControlStaysManual)
{
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ GainControl | Defined$ Self | LoseControl$ EndOfCombat,EOT"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ GainControl | AllValid$ Creature | LoseControl$ EndOfCombat"))
            .isEmpty());
}
