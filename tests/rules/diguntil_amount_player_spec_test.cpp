// DigUntil Amount$ expression and a targeted player's library: DigUntil Amount$ expression and a targeted player's
// library Scripts are made-up cards.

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

TEST(DiguntilAmountPlayerSpecTest, ComputedAmountOnTargetedControllersLibrary)
{
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ "
                  "DBDig\nSVar:DBDig:DB$ DigUntil | Defined$ TargetedController | Valid$ Creature | Amount$ X | "
                  "FoundDestination$ Battlefield | RevealedDestination$ Library | RevealRandomOrder$ True"
                  "\nSVar:X:Count$Valid Land.YouCtrl"));
}

TEST(DiguntilAmountPlayerSpecTest, ComputedAmountOnTargetedPlayersLibrary)
{
    EXPECT_TRUE(supported("TargetOnly | ValidTgts$ Player | SubAbility$ DBDig\nSVar:DBDig:DB$ DigUntil | "
                          "Defined$ Targeted | Valid$ Card.Land | Amount$ X | FoundDestination$ Hand | "
                          "RevealedDestination$ Library | RevealRandomOrder$ True\nSVar:X:Count$Valid Land.YouCtrl"));
    EXPECT_TRUE(supported("DigUntil | ValidTgts$ Opponent | Valid$ Card.Land | Amount$ X | "
                          "RevealedDestination$ Graveyard\nSVar:X:Number$3"));
}

TEST(DiguntilAmountPlayerSpecTest, UnreadableAmountsStayManual)
{
    EXPECT_FALSE(supported("DigUntil | ValidTgts$ Opponent | Valid$ Card.Land | Amount$ 0"));
    EXPECT_FALSE(supported("DigUntil | ValidTgts$ Opponent | Valid$ Card.Land | Amount$ Y\nSVar:Y:Count$NoSuchThing"));
    EXPECT_FALSE(supported("DigUntil | ValidTgts$ Opponent | Valid$ Card.Land | Amount$ Y"));
}
