// t8-786: ChoosePlayer's ChooseSubAbility$ / CantChooseSubAbility$ branches. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:R\nTypes:Sorcery\n") + QString::fromLatin1(body);
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8786ChoosePlayerSubAbilities, BothBranchesAreSupported)
{
    const FaceSupport s = support("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | Random$ True | "
                                  "ChooseSubAbility$ Yes | CantChooseSubAbility$ No\n"
                                  "SVar:Yes:DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 2\n"
                                  "SVar:No:DB$ GainLife | Defined$ You | LifeAmount$ 1\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << qPrintable(s.abilities[0].reasons.join(","));
}

TEST(T8786ChoosePlayerSubAbilities, AMissingBranchSvarStaysManual)
{
    const FaceSupport s = support("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | "
                                  "CantChooseSubAbility$ Gone\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}

TEST(T8786ChoosePlayerSubAbilities, AnUnsupportedBranchLinkStaysManual)
{
    const FaceSupport s = support("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | "
                                  "ChooseSubAbility$ Yes\n"
                                  "SVar:Yes:DB$ NoSuchApiAtAll | Defined$ You\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
