// Token TokenAmount$ with a count expression: Token TokenAmount$ with a count expression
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

TEST(TokenAmountExprSpecTest, CountValidAmount)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ X | TokenScript$ g_1_1_insect | TokenOwner$ You",
                          "SVar:X:Count$Valid Forest.YouCtrl"));
}

TEST(TokenAmountExprSpecTest, InlineCountExpr)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ Count$Valid Creature.YouCtrl | TokenScript$ c_a_treasure_sac"));
}

TEST(TokenAmountExprSpecTest, CountXPaid)
{
    EXPECT_TRUE(supported("Token | TokenAmount$ X | TokenScript$ w_1_1_soldier", "SVar:X:Count$xPaid"));
}

TEST(TokenAmountExprSpecTest, AttackingYouShapeStaysManual)
{
    EXPECT_FALSE(supported("Token | TokenAmount$ X | TokenScript$ g_1_2_spider_reach | TokenOwner$ You",
                           "SVar:X:Count$Valid Creature.attackingYou"));
}

TEST(TokenAmountExprSpecTest, CrewSizeStaysManual)
{
    EXPECT_FALSE(supported("Token | TokenAmount$ Count$CrewSize | TokenScript$ c_a_treasure_sac"));
}

TEST(TokenAmountExprSpecTest, UnknownExprStaysManual)
{
    EXPECT_FALSE(supported("Token | TokenAmount$ X | TokenScript$ w_1_1_soldier", "SVar:X:Count$NoSuchShapeAtAll"));
}
