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

namespace
{
ReplacementSpec parseRemoval(const QString &target,
                             const QString &body,
                             const QString &extra = " | PreventionEffect$ True | AlwaysReplace$ True")
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ " +
                                                  target + " | ReplaceWith$ Lose" + extra));
    face.svars.insert("Lose", body);
    face.svars.insert("X", "ReplaceCount$DamageAmount");
    face.svars.insert("Y", "ReplaceCount$DamageAmount/HalfUp");
    return ReplacementSpec::parse(face, face.replacements[0]);
}
} // namespace

// F2-7: "prevent that damage and remove a / that many +1/+1 counter(s)".
TEST(DamageToCounters, RemovalInsteadOfDamage)
{
    const ReplacementSpec one =
        parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1");
    ASSERT_EQ(one.kind, ReplacementSpec::DamageCounterRemovalLine);
    EXPECT_EQ(one.damageRemoval.counterType, "+1/+1");
    EXPECT_EQ(one.damageRemoval.count, 1);
    EXPECT_FALSE(one.damageRemoval.thatMany);
    EXPECT_FALSE(one.damageRemoval.needsCounter);
    const ReplacementSpec many =
        parseRemoval("Card.Self+counters_GE1_P1P1",
                     "DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X");
    ASSERT_EQ(many.kind, ReplacementSpec::DamageCounterRemovalLine);
    EXPECT_TRUE(many.damageRemoval.thatMany);
    EXPECT_TRUE(many.damageRemoval.needsCounter);
}

TEST(DamageToCounters, OtherRemovalsStayUnsupported)
{
    const QString one = "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1";
    EXPECT_EQ(parseRemoval("Creature.YouCtrl", one).kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", one, " | PreventionEffect$ True").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", one + " | SubAbility$ DBMore").kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", one,
                           " | PreventionEffect$ True | AlwaysReplace$ True | ValidSource$ Creature")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Y").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1").kind,
              ReplacementSpec::Unsupported);
}
