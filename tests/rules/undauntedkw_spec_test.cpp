// Undaunted keyword: Undaunted keyword
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(UndauntedkwSpecTest, BareKeywordIsSupported)
{
    const FaceSupport s = checkSupport(
        CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:4 U\nTypes:Sorcery\nK:Undaunted\nA:SP$ Draw | NumCards$ 1\n"))
            .faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
}

TEST(UndauntedkwSpecTest, ExtraTextStaysManual)
{
    const FaceSupport s = checkSupport(
        CardScript::parse(
            QStringLiteral("Name:Test\nManaCost:4 U\nTypes:Sorcery\nK:Undaunted:2\nA:SP$ Draw | NumCards$ 1\n"))
            .faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.contains(QStringLiteral("keyword:Undaunted.shape")));
}
