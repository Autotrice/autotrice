// Fabricate keyword: `K:Fabricate:N` expands into an enters trigger offering N +1/+1 counters or N Servo tokens.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keyword)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nK:") +
                             QString::fromLatin1(keyword) + QLatin1Char('\n'));
}
} // namespace

TEST(FabricateSpecTest, ExpandsIntoEntersTriggerAndChoice)
{
    const CardScript script = parse("Fabricate:2");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Destination")), QStringLiteral("Battlefield"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    EXPECT_TRUE(face.svars.value(rules::keywordSVar(u"FabricateCounters")).contains(QStringLiteral("CounterNum$ 2")));
    EXPECT_TRUE(face.svars.value(rules::keywordSVar(u"FabricateServos")).contains(QStringLiteral("TokenAmount$ 2")));
}

TEST(FabricateSpecTest, SupportedAndRecognised)
{
    for (const char *keyword : {"Fabricate:1", "Fabricate:3"}) {
        const FaceSupport s = checkSupport(parse(keyword).faces[0]);
        ASSERT_EQ(s.abilities.size(), 1) << keyword;
        EXPECT_TRUE(s.abilities[0].supported) << keyword << ' ' << s.abilities[0].reasons.join(',').toStdString();
        ASSERT_EQ(s.keywordLines.size(), 1);
        EXPECT_TRUE(s.keywordLines[0].recognised);
        EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
    }
}

TEST(FabricateSpecTest, TwoInstancesAreSeparateTriggers)
{
    const CardScript script = CardScript::parse(QStringLiteral(
        "Name:Test\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\nK:Fabricate:1\nK:Fabricate:2\n"));
    EXPECT_EQ(script.faces[0].triggers.size(), 2);
    EXPECT_TRUE(script.faces[0].svars.contains(QStringLiteral("__kw_FabricateCounters1")));
}

TEST(FabricateSpecTest, OtherShapesStayManual)
{
    for (const char *keyword : {"Fabricate:X", "Fabricate:0", "Fabricate"}) {
        const CardScript script = parse(keyword);
        EXPECT_TRUE(script.faces[0].triggers.isEmpty()) << keyword;
        const FaceSupport s = checkSupport(script.faces[0]);
        ASSERT_EQ(s.keywordLines.size(), 1);
        EXPECT_EQ(s.keywordLines[0].reasons, QStringList{QStringLiteral("keyword:Fabricate.shape")}) << keyword;
    }
}
