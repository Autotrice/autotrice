// Dungeon rooms that need targets, and Venture for a named player
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::supported;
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

TEST(VentureRoomsSpecTest, ManyPlayerFormsStayManual)
{
    EXPECT_FALSE(supported("Venture | Defined$ Player"));
    EXPECT_FALSE(supported("Venture | Defined$ Opponent"));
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
