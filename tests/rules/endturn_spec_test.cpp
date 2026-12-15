// EndTurn: exile the stack and end the turn: EndTurn: exile the stack and end the turn
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(EndturnSpecTest, BareEndTurnIsSupported)
{
    EXPECT_TRUE(supported("EndTurn | Cost$ 1 U U"));
}

TEST(EndturnSpecTest, EndTurnAsSubAbilityIsSupported)
{
    EXPECT_TRUE(supported("Draw | NumCards$ 7 | SubAbility$ DBEnd", "SVar:DBEnd:DB$ EndTurn"));
}

TEST(EndturnSpecTest, EndTurnWithAnyParameterStaysManual)
{
    EXPECT_FALSE(supported("EndTurn | Defined$ You"));
    EXPECT_FALSE(supported("EndTurn | ValidTgts$ Player"));
}
