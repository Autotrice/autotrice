// t8-604: PumpAll Defined$ TargetedOrController (the targeted player, or the targeted card's controller).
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

TEST(T8604WhoChoosesTest, PumpAllNamesTargetedPlayerOrItsController)
{
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ 4 | SubAbility$ DBPump",
                          "SVar:DBPump:DB$ PumpAll | Defined$ TargetedOrController | ValidCards$ Creature | "
                          "KW$ HIDDEN CARDNAME can't block."));
}

TEST(T8604WhoChoosesTest, PumpAllWithoutAnyTargetStaysManual)
{
    EXPECT_FALSE(supported("PumpAll | Defined$ TargetedOrController | ValidCards$ Creature | "
                           "KW$ HIDDEN CARDNAME can't block."));
}
