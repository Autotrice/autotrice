/** @file damage_to_counters_test.cpp
 *  @brief DAMAGE-COUNTERS: `Event$ DamageDone | ValidTarget$ Card.Self | ReplaceWith$ <PutCounter>` lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &put, const QString &extra = {}, const QString &x = "ReplaceCount$DamageAmount")
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(
        "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Counters" + extra));
    face.svars.insert("Counters", put);
    face.svars.insert("X", x);
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

TEST(DamageToCounters, PlusAndMinusCounters)
{
    const ReplacementSpec grow =
        parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X");
    ASSERT_EQ(grow.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(grow.damageAmount.mode, ReplacementSpec::DamageAmount::ToCounters);
    EXPECT_EQ(grow.damageAmount.counterType, "+1/+1");
    const ReplacementSpec shrink = parse(
        "DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ M1M1 | CounterNum$ X", " | PreventionEffect$ True");
    ASSERT_EQ(shrink.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(shrink.damageAmount.counterType, "-1/-1");
}

TEST(DamageToCounters, OtherShapesStayUnsupported)
{
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X", {}, "Count$Valid Card").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X", " | ValidSource$ Card.YouCtrl")
                  .kind,
              ReplacementSpec::Unsupported);
}
