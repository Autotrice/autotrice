// RememberTokens$ on a Token link that makes its token attached: the token is remembered for the next link.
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

TEST(T8ZoneMoveEntersAttachedTest, AttachedTokenMayRememberItself)
{
    EXPECT_TRUE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature.YouCtrl | "
                          "RememberTokens$ True | SubAbility$ DBClean",
                          "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True"));
}

TEST(T8ZoneMoveEntersAttachedTest, AttachedTokenStillRefusesTappedAndImprint)
{
    EXPECT_FALSE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature | "
                           "TokenTapped$ True"));
    EXPECT_FALSE(supported("Token | TokenScript$ role_monster | AttachedTo$ Targeted | ValidTgts$ Creature | "
                           "ImprintTokens$ True"));
}
