// RevealHand Optional and remember params: RevealHand Optional and remember params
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

TEST(RevealHandParamsSpecTest, OptionalAndRememberParamsAreSupported)
{
    EXPECT_TRUE(supported("RevealHand | Defined$ You | Optional$ True"));
    EXPECT_TRUE(supported("RevealHand | Defined$ Player.Opponent | RememberRevealedPlayer$ True"));
    EXPECT_TRUE(supported("RevealHand | Defined$ Player.Opponent | RememberRevealed$ True"));
    EXPECT_TRUE(supported("RevealHand | ValidTgts$ Opponent | RememberTargets$ True"));
    // A spell has no permanent to imprint on: the revealed cards stay in the resolve's memory.
    EXPECT_TRUE(supported("RevealHand | Defined$ You | ImprintRevealed$ True"));
}

TEST(RevealHandParamsSpecTest, UnsupportedFormsStayManual)
{
    EXPECT_FALSE(supported("RevealHand | Defined$ You | Optional$ Maybe"));
    EXPECT_FALSE(supported("RevealHand | Defined$ You | ImprintRevealed$ Maybe"));
    EXPECT_FALSE(supported("RevealHand | Defined$ You | RememberTargets$ Sometimes"));
}
