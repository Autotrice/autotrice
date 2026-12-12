// Rules tests for Mode$ AssignCombatDamageAsUnblocked (CR 510.1c); scripts are made-up cards in Forge syntax.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>

using namespace rules;

namespace
{

CombatRestriction parse(const char *line)
{
    return CombatRestriction::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

TEST(AssignUnblockedRules, OptionalSelfStaticStaysManual)
{
    const CombatRestriction r =
        parse("Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Optional$ True | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::AssignUnblocked);
    EXPECT_FALSE(r.isSupported());
    EXPECT_TRUE(r.reasons.contains(QStringLiteral("param:Optional")));
}

TEST(AssignUnblockedRules, MandatorySelfStaticIsSupported)
{
    const CombatRestriction r = parse("Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Description$ x");
    EXPECT_EQ(r.kind, CombatRestriction::AssignUnblocked);
    EXPECT_TRUE(r.isSupported());
}

TEST(AssignUnblockedRules, RememberedStaticIsSupported)
{
    const CombatRestriction r = parse("Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.IsRemembered");
    EXPECT_EQ(r.kind, CombatRestriction::AssignUnblocked);
    EXPECT_TRUE(r.isSupported());
}

TEST(AssignUnblockedRules, PresenceConditionIsParsed)
{
    const CombatRestriction r =
        parse("Mode$ AssignCombatDamageAsUnblocked | IsPresent$ Card.Self+attacking | ValidCard$ Creature.YouCtrl");
    EXPECT_EQ(r.kind, CombatRestriction::AssignUnblocked);
    EXPECT_TRUE(r.condition.conditional);
    EXPECT_TRUE(r.isSupported());
}

TEST(AssignUnblockedRules, UnknownParamIsReported)
{
    const CombatRestriction r = parse("Mode$ AssignCombatDamageAsUnblocked | ValidCard$ Card.Self | Bogus$ 1");
    EXPECT_FALSE(r.isSupported());
}

} // namespace
