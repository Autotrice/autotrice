// A refusal is `RefusalReason{Category, api, key, detail}`, and its text is the reason string the coverage dump
// and the gap log have always read.

#include <gtest/gtest.h>
#include <libcockatrice/rules/refusal_reason.h>

using namespace rules;

TEST(RefusalReason, legacyRoundTrip)
{
    const char *samples[] = {"param:ChangeZone.Defined",
                             "param:ConditionCheckSVar",
                             "param:RepeatEach.RepeatCards:memory",
                             "trigger-param:Phase.IsPresent",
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
    const RefusalReason triggerParam = RefusalReason::fromLegacy(QStringLiteral("trigger-param:Phase.IsPresent"));
    EXPECT_EQ(triggerParam.category, RefusalReason::Category::TriggerParam);
    EXPECT_EQ(triggerParam.api, QStringLiteral("Phase"));
    EXPECT_EQ(triggerParam.key, QStringLiteral("IsPresent"));
    EXPECT_EQ(triggerParam, RefusalReason::triggerParam(QStringLiteral("Phase"), QStringLiteral("IsPresent")));
    EXPECT_EQ(RefusalReason::triggerParam(QStringLiteral("Phase"), QStringLiteral("IsPresent")).toString(),
              QStringLiteral("trigger-param:Phase.IsPresent"));
    EXPECT_EQ(RefusalReason::unsupportedApi(QStringLiteral("Heist")).toString(), QStringLiteral("api:Heist"));
}

// One reason added twice is one reason. A family's own list is taken as it wrote it, so the dump's text is unchanged.
TEST(RefusalReason, resultDedupes)
{
    CheckResult result;
    result.refuse(RefusalReason::expr(QStringLiteral("A"), QStringLiteral("B")));
    result.refuse(RefusalReason::param(QStringLiteral("A"), QStringLiteral("B")));
    result.refuse(RefusalReason::expr(QStringLiteral("A"), QStringLiteral("B")));
    EXPECT_EQ(result.legacyStrings(), QStringList({QStringLiteral("expr:A.B"), QStringLiteral("param:A.B")}));
    result.refuse(QStringList({QStringLiteral("cost:X"), QStringLiteral("cost:X")}));
    EXPECT_EQ(result.legacyStrings().count(QStringLiteral("cost:X")), 2);
}

TEST(RefusalReason, settleRemovesEveryMatchInPlace)
{
    CheckResult result;
    result.refuse({QStringLiteral("expr:A.B"), QStringLiteral("param:A.C"), QStringLiteral("param:A.C"),
                   QStringLiteral("expr:A.D")});
    EXPECT_TRUE(result.contains(RefusalReason::param(QStringLiteral("A"), QStringLiteral("C"))));
    result.settle(RefusalReason::param(QStringLiteral("A"), QStringLiteral("C")));
    EXPECT_EQ(result.legacyStrings(), QStringList({QStringLiteral("expr:A.B"), QStringLiteral("expr:A.D")}));
}

TEST(RefusalReason, answeredReasonsAreNotRaised)
{
    CheckResult result;
    result.answered = [](const RefusalReason &reason) { return reason.category == RefusalReason::Category::Param; };
    result.refuse({QStringLiteral("param:A.B"), QStringLiteral("expr:A.B")});
    result.raise(QStringLiteral("param:A.C"));
    EXPECT_EQ(result.legacyStrings(), QStringList({QStringLiteral("expr:A.B"), QStringLiteral("param:A.C")}));
}
