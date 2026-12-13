// BLOCKER-ATTRIBUTION: an unreadable value is reported by what is missing (`count:`, `valid:`, `defined:`), not by the
// API that wanted it. Lines are made-up Forge syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars = {{"X", "Count$Valid Creature.YouCtrl"}, {"Q", "Count$NoSuchHead"}};

QStringList check(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(text), false, &kSvars);
}

QStringList causesOfQ()
{
    return CountExpr::parseAmount("Q", kSvars).unsupported;
}
} // namespace

TEST(BlockerAttributionTest, AmountNamesTheUnreadableCount)
{
    ASSERT_FALSE(causesOfQ().isEmpty());
    EXPECT_TRUE(causesOfQ().first().startsWith("count:"));
    EXPECT_EQ(check("SP$ Draw | NumCards$ Q"), causesOfQ());
    EXPECT_EQ(check("SP$ Draw | NumCards$ Missing"), QStringList{"expr:Draw.NumCards"});
}

TEST(BlockerAttributionTest, ConditionCheckSVarNamesTheCountOnce)
{
    EXPECT_EQ(check("SP$ Draw | ConditionCheckSVar$ Q | ConditionSVarCompare$ GEQ"), causesOfQ());
}

TEST(BlockerAttributionTest, LinkGateNamesSelectorAndDefined)
{
    const LinkGate valid = LinkGate::parse(ScriptAbility::parse("SP$ Draw | ConditionPresent$ Creature.bogus"));
    ASSERT_EQ(valid.reasons.size(), 1);
    EXPECT_TRUE(valid.reasons.first().startsWith("valid:"));
    const LinkGate defined =
        LinkGate::parse(ScriptAbility::parse("SP$ Draw | ConditionPresent$ Card | ConditionDefined$ Bogus"));
    EXPECT_EQ(defined.reasons, QStringList{"defined:Bogus"});
}

TEST(BlockerAttributionTest, ReadableCountKeepsThePerApiTag)
{
    // Nothing is missing from the reader here: the API simply can't take it. (A bare Mill now parses with NumCards$ 1.)
    EXPECT_EQ(check("SP$ Mill | ValidTgts$ Player"), QStringList{});
    EXPECT_EQ(check("SP$ Draw | NumCards$ Missing"), QStringList{"expr:Draw.NumCards"});
}
