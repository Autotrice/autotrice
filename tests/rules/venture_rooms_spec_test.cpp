// Dungeon rooms that need targets, and Venture for a named player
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

TEST(VentureRoomsSpecTest, DefinedYouStaysSupported)
{
    EXPECT_TRUE(supported("Venture"));
    EXPECT_TRUE(supported("Venture | Defined$ You"));
}

TEST(VentureRoomsSpecTest, ChosenPlayerIsSupportedOnlyAfterAChoice)
{
    // Triggered* forms are gated by the trigger scope in checkLinkParams; ChosenPlayer by an earlier ChoosePlayer.
    const ScriptAbility venture = ScriptAbility::parse(QStringLiteral("DB$ Venture | Defined$ ChosenPlayer"));
    EXPECT_TRUE(checkAbilityLink(venture, /*playerChosen=*/true).isEmpty());
    EXPECT_FALSE(checkAbilityLink(venture, /*playerChosen=*/false).isEmpty());
}

TEST(VentureRoomsSpecTest, NamedPlayerFormsAreReadAndBogusIsNot)
{
    // Player / Opponent are among the Defined$ players the shared reader resolves from the ability's context.
    EXPECT_TRUE(supported("Venture | Defined$ Player"));
    EXPECT_TRUE(supported("Venture | Defined$ Opponent"));
    EXPECT_FALSE(supported("Venture | Defined$ Bogus"));
}

TEST(VentureRoomsSpecTest, TargetedRoomAbilityIsSupported)
{
    const QString text = QStringLiteral("Name:Test Pit\nTypes:Dungeon\nK:Dungeon:Pit\n"
                                        "SVar:Pit:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 2 | RoomName$ Pit\n");
    const CardScript script = CardScript::parse(text);
    ASSERT_FALSE(script.faces.isEmpty());
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(script.faces[0].svars.value("Pit"))).isEmpty());
}
