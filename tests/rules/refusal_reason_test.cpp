// #4656: a refusal is `RefusalReason{Category, api, key, detail}`, and its text is the reason string the coverage dump
// and the gap log have always read.

#include <gtest/gtest.h>
#include <libcockatrice/rules/refusal_reason.h>

using namespace rules;

TEST(RefusalReason, legacyRoundTrip)
{
    const char *samples[] = {"param:ChangeZone.Defined",
                             "param:ConditionCheckSVar",
                             "param:RepeatEach.RepeatCards:memory",
                             "expr:Discover.Num",
                             "targets:none",
                             "defined:ChangeX.",
                             "defined:Targeted",
                             "api:OpenAttraction",
                             "zone:ChangeZone.Origin.Exile",
                             "cost:.x",
                             "condition:Remembered",
                             "trigger:ChaosEnsues",
                             "static:ReduceCost:cond:Relative",
                             "valid:(none)",
                             "no colon at all",
                             "param:Play.Valid extra words",
                             ""};
    for (const char *sample : samples) {
        const QString text = QString::fromLatin1(sample);
        EXPECT_EQ(RefusalReason::fromLegacy(text).toString(), text) << sample;
    }
    const RefusalReason parsed = RefusalReason::fromLegacy(QStringLiteral("param:ChangeZone.Defined"));
    EXPECT_EQ(parsed.category, RefusalReason::Category::Param);
    EXPECT_EQ(parsed.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(parsed.key, QStringLiteral("Defined"));
    EXPECT_EQ(RefusalReason::unsupportedApi(QStringLiteral("Heist")).toString(), QStringLiteral("api:Heist"));
}

TEST(RefusalReason, resultDedupes)
{
    CheckResult result;
    result.refuse({QStringLiteral("expr:A.B"), QStringLiteral("param:A.B"), QStringLiteral("expr:A.B")});
    EXPECT_EQ(result.legacyStrings(), QStringList({QStringLiteral("expr:A.B"), QStringLiteral("param:A.B")}));
}

TEST(RefusalReason, settleRemovesInPlace)
{
    CheckResult result;
    result.refuse({QStringLiteral("expr:A.B"), QStringLiteral("param:A.C"), QStringLiteral("expr:A.D")});
    EXPECT_TRUE(result.settle(RefusalReason::Category::Param, u"C"));
    EXPECT_FALSE(result.settle(RefusalReason::Category::Param, u"C"));
    EXPECT_EQ(result.legacyStrings(), QStringList({QStringLiteral("expr:A.B"), QStringLiteral("expr:A.D")}));
}
