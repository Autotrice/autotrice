// Landwalk keyword forms: `K:Landwalk:<ValidLand>` and `K:<Basic>walk` are recognised keywords.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
KeywordSupport keywordOf(const char *line)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:2/2\nK:") +
                         QString::fromLatin1(line) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.keywordLines.value(0);
}

bool parsed(const char *line)
{
    const KeywordSupport k = keywordOf(line);
    return k.recognised && k.parsed && k.reasons.isEmpty();
}
} // namespace

TEST(LandwalkkwSpecTest, BasicTypeForms)
{
    EXPECT_TRUE(parsed("Landwalk:Forest"));
    EXPECT_TRUE(parsed("Landwalk:Swamp"));
    EXPECT_TRUE(parsed("Swampwalk"));
    EXPECT_TRUE(parsed("Plainswalk"));
}

TEST(LandwalkkwSpecTest, SnowNonbasicLegendaryAndArtifactForms)
{
    EXPECT_TRUE(parsed("Landwalk:Land.Snow:Snow land"));
    EXPECT_TRUE(parsed("Landwalk:Land.nonBasic:Nonbasic land"));
    EXPECT_TRUE(parsed("Landwalk:Land.Legendary:Legendary land"));
    EXPECT_TRUE(parsed("Landwalk:Land.Artifact:artifact land"));
}

TEST(LandwalkkwSpecTest, MultiTypeForms)
{
    EXPECT_TRUE(parsed("Landwalk:Island,Swamp"));
    EXPECT_TRUE(parsed("Landwalk:Forest,Mountain:Forest or Mountain"));
}

TEST(LandwalkkwSpecTest, UnreadableSelectorsStayManual)
{
    const KeywordSupport k = keywordOf("Landwalk:Land.Fnord:Strange land");
    EXPECT_TRUE(k.recognised);
    EXPECT_FALSE(k.parsed);
    EXPECT_TRUE(k.reasons.contains(QStringLiteral("keyword:Landwalk.selector")));
    EXPECT_FALSE(parsed("Landwalk"));
}

TEST(LandwalkkwSpecTest, SelectorTextStripsReminderText)
{
    EXPECT_EQ(landwalkSelectorText(QStringLiteral("Landwalk:Land.nonBasic:Nonbasic land")),
              QStringLiteral("Land.nonBasic"));
    EXPECT_EQ(landwalkSelectorText(QStringLiteral("Landwalk:Forest")), QStringLiteral("Forest"));
    EXPECT_EQ(landwalkSelectorText(QStringLiteral("Mountainwalk")), QStringLiteral("Mountain"));
    EXPECT_TRUE(landwalkSelectorText(QStringLiteral("Flying")).isEmpty());
}

TEST(LandwalkkwSpecTest, EvasionKeywordsOutOfScopeUntouched)
{
    EXPECT_FALSE(keywordOf("Fear").recognised);
    EXPECT_FALSE(keywordOf("Shadow").recognised);
}
