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
    const ReplacementSpec grow = parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X");
    ASSERT_EQ(grow.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(grow.damageAmount().mode, ReplacementSpec::DamageAmount::ToCounters);
    EXPECT_EQ(grow.damageAmount().counterType, "+1/+1");
    const ReplacementSpec shrink = parse("DB$ PutCounter | Defined$ ReplacedTarget | CounterType$ M1M1 | CounterNum$ X",
                                         " | PreventionEffect$ True");
    ASSERT_EQ(shrink.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(shrink.damageAmount().counterType, "-1/-1");
}

TEST(DamageToCounters, AFixedCountAndASourceFilterAreRead)
{
    // Since #2823 (Ironscale Hydra puts one counter, only for damage from a creature).
    const ReplacementSpec one = parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1");
    ASSERT_EQ(one.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(one.damageAmount().mode, ReplacementSpec::DamageAmount::ToCounters);
    EXPECT_EQ(one.damageAmount().counterAmount, 1);
    EXPECT_TRUE(one.damageAmount().countersOnHolder);
    const ReplacementSpec source =
        parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X", " | ValidSource$ Card.YouCtrl");
    ASSERT_EQ(source.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(source.damageAmount().mode, ReplacementSpec::DamageAmount::ToCounters);
    EXPECT_EQ(source.damageAmount().counterAmount, 0); // that many
    EXPECT_FALSE(source.damageAmount().filter.anySource);
}

TEST(DamageToCounters, AnotherKindOfCounterIsReadAsAPlainBody)
{
    // Not the counter line above, but damage to a card runs its body as a chain since #2810.
    const ReplacementSpec spec = parse("DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X");
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Chain);
}

TEST(DamageToCounters, CountersOnTheHolderForOtherDamageAreABody)
{
    // The damage is not dealt to the holder, so this is not the counter line above: the damage body path runs it.
    CardFace face;
    face.replacements.append(ScriptAbility::parse("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | "
                                                  "ReplaceWith$ Counters | PreventionEffect$ True"));
    face.svars.insert("Counters", "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X");
    face.svars.insert("X", "ReplaceCount$DamageAmount");
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements[0]);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::PutCounter);
}

TEST(DamageToCounters, ARemovalFromTheVictimIsABody)
{
    // Read since #3069 (Underdark Beholder).
    EXPECT_EQ(parse("DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X").kind,
              ReplacementSpec::DamageBodyLine);
}

TEST(DamageToCounters, UnreadableShapesStayUnsupported)
{
    // An amount that is not the damage, and a card the body cannot name.
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X", {}, "Count$Valid Card").kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parse("DB$ PutCounter | Defined$ Targeted | CounterType$ DEPLETION | CounterNum$ X").kind,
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
    EXPECT_EQ(one.damageRemoval().counterType, "+1/+1");
    EXPECT_EQ(one.damageRemoval().count, 1);
    EXPECT_FALSE(one.damageRemoval().thatMany);
    EXPECT_FALSE(one.damageRemoval().needsCounter);
    const ReplacementSpec many =
        parseRemoval("Card.Self+counters_GE1_P1P1",
                     "DB$ RemoveCounter | Defined$ ReplacedTarget | CounterType$ P1P1 | CounterNum$ X");
    ASSERT_EQ(many.kind, ReplacementSpec::DamageCounterRemovalLine);
    EXPECT_TRUE(many.damageRemoval().thatMany);
    EXPECT_TRUE(many.damageRemoval().needsCounter);
}

TEST(DamageToCounters, OtherRemovalsAreReadAsAPlainBody)
{
    const QString one = "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1";
    for (const ReplacementSpec &spec :
         {parseRemoval("Creature.YouCtrl", one), parseRemoval("Card.Self", one, " | PreventionEffect$ True"),
          parseRemoval("Card.Self", one, " | PreventionEffect$ True | AlwaysReplace$ True | ValidSource$ Creature"),
          parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Y"),
          parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1")}) {
        EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
        EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Chain);
    }
}

TEST(DamageToCounters, UnreadableRemovalsStayUnsupported)
{
    // A next link that doesn't exist, and a kind of counter somebody would have to choose.
    EXPECT_EQ(parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | "
                                        "SubAbility$ DBMore")
                  .kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseRemoval("Card.Self", "DB$ RemoveCounter | Defined$ Self | CounterType$ Any | CounterNum$ 1").kind,
              ReplacementSpec::Unsupported);
}
