// Mana Defined$ You with ValidTgts$ Opponent: Mana Defined$ You with ValidTgts$ Opponent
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

TEST(ManaTargetedOpponentSpecTest, DefinedYouWithOpponentTargetAmountIsSupported)
{
    EXPECT_TRUE(supported("Mana | Defined$ You | ValidTgts$ Opponent | Produced$ R | Amount$ X",
                          "SVar:X:TargetedPlayer$CardsInHand"));
    EXPECT_TRUE(supported("Mana | Defined$ You | ValidTgts$ Opponent | Produced$ R | Amount$ 2"));
}

TEST(ManaTargetedOpponentSpecTest, OtherDefinedWithTargetStaysManual)
{
    EXPECT_FALSE(supported("Mana | Defined$ Opponent | ValidTgts$ Opponent | Produced$ R | Amount$ 2"));
    EXPECT_FALSE(supported("Mana | Defined$ Player | ValidTgts$ Opponent | Produced$ R | Amount$ 2"));
}

TEST(ManaTargetedOpponentSpecTest, CardTargetWithDefinedYouStaysManual)
{
    EXPECT_FALSE(supported("Mana | Defined$ You | ValidTgts$ Creature | Produced$ R | Amount$ 2"));
}

TEST(ManaTargetedOpponentSpecTest, SeveralTargetsWithDefinedYouStayManual)
{
    EXPECT_FALSE(supported("Mana | Defined$ You | ValidTgts$ Opponent | TargetMax$ 2 | Produced$ R | Amount$ 2"));
}
