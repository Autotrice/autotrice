// Mobilize keyword: `K:Mobilize:N` expands to an Attacks trigger that makes N tapped-and-attacking Warrior tokens
// sacrificed at the next end step. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keywords)
{
    return CardScript::parse(QStringLiteral("Name:Test Raider\nManaCost:2 R\nTypes:Creature Human\nPT:2/2\n") +
                             QString::fromLatin1(keywords) + QLatin1Char('\n'));
}
} // namespace

TEST(MobilizekwSpecTest, ExpandsToAttackTokenTrigger)
{
    const CardScript script = parse("K:Mobilize:3");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    EXPECT_EQ(face.triggers[0].kind, QStringLiteral("Mode"));
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("Attacks"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidCard")), QStringLiteral("Card.Self"));
    const ScriptAbility token =
        ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(token.api, QStringLiteral("Token"));
    EXPECT_EQ(token.param(QStringLiteral("TokenAmount")), QStringLiteral("3"));
    EXPECT_EQ(token.param(QStringLiteral("TokenScript")), QStringLiteral("r_1_1_warrior"));
    EXPECT_EQ(token.param(QStringLiteral("TokenTapped")), QStringLiteral("True"));
    EXPECT_EQ(token.param(QStringLiteral("TokenAttacking")), QStringLiteral("True"));
    EXPECT_EQ(token.param(QStringLiteral("AtEOT")), QStringLiteral("Sacrifice"));
}

TEST(MobilizekwSpecTest, FaceIsSupported)
{
    const FaceSupport s = checkSupport(parse("K:Mobilize:2").faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty()) << s.keywordLines[0].reasons.join(",").toStdString();
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}

TEST(MobilizekwSpecTest, SeveralInstancesAreSeparateTriggers)
{
    const CardScript script = parse("K:Mobilize:1\nK:Mobilize:2");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_NE(face.triggers[0].param(QStringLiteral("Execute")), face.triggers[1].param(QStringLiteral("Execute")));
}

TEST(MobilizekwSpecTest, NonNumericAmountStaysManual)
{
    for (const char *kw : {"K:Mobilize:X", "K:Mobilize", "K:Mobilize:0", "K:Mobilize:2:Extra"}) {
        const CardScript script = parse(kw);
        EXPECT_TRUE(script.faces[0].triggers.isEmpty()) << kw;
        const FaceSupport s = checkSupport(script.faces[0]);
        ASSERT_EQ(s.keywordLines.size(), 1) << kw;
        EXPECT_FALSE(s.keywordLines[0].reasons.isEmpty()) << kw;
    }
}
