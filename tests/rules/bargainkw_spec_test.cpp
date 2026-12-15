// Bargain keyword: `K:Bargain` is a recognised bare keyword (the sacrifice cost is paid by hand). The bargained
// state is not recorded by the server, so a script that reads it stays manual with a reason.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *keyword, const char *rest)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1 R\nTypes:Instant\n") + QString::fromLatin1(keyword) +
                         QLatin1Char('\n') + QString::fromLatin1(rest) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}

const char *kPlain = "A:SP$ Draw | NumCards$ 1";
} // namespace

TEST(BargainkwSpecTest, BareKeywordIsRecognised)
{
    const FaceSupport s = support("K:Bargain", kPlain);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_EQ(s.keywordLines[0].family, QStringLiteral("Bargain"));
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].parsed);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
}

TEST(BargainkwSpecTest, KeywordWithFieldsStaysManual)
{
    const FaceSupport s = support("K:Bargain:Sacrifice<1/Creature>", kPlain);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_FALSE(s.keywordLines[0].parsed);
    EXPECT_EQ(s.keywordLines[0].reasons, QStringList{QStringLiteral("keyword:Bargain.shape")});
}

TEST(BargainkwSpecTest, ReadingTheBargainedStateStaysManual)
{
    const FaceSupport s =
        support("K:Bargain", "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ X\nSVar:X:Count$Bargained.3.2");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_EQ(s.abilities[0].reasons, QStringList{QStringLiteral("count:Bargained")});
}

TEST(BargainkwSpecTest, SpellThatIgnoresTheStateIsSupported)
{
    const FaceSupport s = support("K:Bargain", kPlain);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported);
}
