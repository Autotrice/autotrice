// W23-3: ManaConvert server enforcement, Mana.ValidTgts, and remaining mana-x: W23-3: ManaConvert server enforcement,
// Mana.ValidTgts, and remaining mana-x Scripts are made-up cards.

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

TEST(ManaConvertValidtgtsSpecTest, PlayerTargetIsSupported)
{
    EXPECT_TRUE(supported("Mana | ValidTgts$ Player | Produced$ R | Amount$ 2"));
    EXPECT_TRUE(supported("Mana | ValidTgts$ Opponent | Produced$ Any"));
    EXPECT_TRUE(supported("Mana | ValidTgts$ Player | Produced$ C | TargetMin$ 1 | TargetMax$ 1"));
}

TEST(ManaConvertValidtgtsSpecTest, CardTargetStaysManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Creature | Produced$ R"));
    EXPECT_FALSE(supported("Mana | ValidTgts$ Any | Produced$ R"));
}

TEST(ManaConvertValidtgtsSpecTest, TargetWithDefinedStaysManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Player | Defined$ Opponent | Produced$ R"));
}

TEST(ManaConvertValidtgtsSpecTest, SeveralTargetsStayManual)
{
    EXPECT_FALSE(supported("Mana | ValidTgts$ Player | Produced$ R | TargetMax$ 2"));
}
