// ChangeZoneAll Defined$ You / Opponent / Player and the target / trigger player forms, and SacrificeAll Defined$
// Remembered / Targeted: the support check. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &defined)
{
    const QString text = "Name:Test Defined\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ChangeZoneAll | Defined$ " + defined +
                         " | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile\n";
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

bool faceSupported(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(ZoneAllDefined, PlayerFormsAreSupported)
{
    EXPECT_TRUE(supported("You"));
    EXPECT_TRUE(supported("Opponent"));
    EXPECT_TRUE(supported("Player"));
}

TEST(ZoneAllDefined, OtherFormsStayManual)
{
    EXPECT_FALSE(supported("TargetedPlayer"));
    EXPECT_FALSE(supported("TargetedController"));
    EXPECT_FALSE(supported("TriggeredPlayer"));
    EXPECT_FALSE(supported("Remembered"));
    EXPECT_FALSE(supported("TargetedOwner"));
    EXPECT_FALSE(supported("Player.IsRemembered"));
}

TEST(ZoneAllDefined, SacrificeAllTargetedCardIsSupportedAfterATarget)
{
    EXPECT_TRUE(faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\n"
                              "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBSac\n"
                              "SVar:DBSac:DB$ SacrificeAll | Defined$ Targeted | RememberSacrificed$ True\n"));
}

TEST(ZoneAllDefined, SacrificeAllWithItsOwnCardTargetIsSupported)
{
    // automated by #1983: the targeted permanent is the one its controller sacrifices.
    EXPECT_TRUE(faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\n"
                              "A:SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Creature\n"));
}

TEST(ZoneAllDefined, SacrificeAllWithItsOwnPlayerTargetStaysManual)
{
    // A player target names no card to sacrifice; a ValidCards$ sweep beside a target is not read either.
    EXPECT_FALSE(faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\n"
                               "A:SP$ SacrificeAll | Defined$ Targeted | ValidTgts$ Player\n"));
    EXPECT_FALSE(faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\n"
                               "A:SP$ SacrificeAll | ValidCards$ Creature | ValidTgts$ Creature\n"));
}

TEST(ZoneAllDefined, SacrificeAllTargetedWithoutTargetStaysManual)
{
    EXPECT_FALSE(faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\nA:SP$ SacrificeAll | Defined$ Targeted\n"));
}

TEST(ZoneAllDefined, SacrificeAllRememberedNeedsAProducer)
{
    EXPECT_FALSE(
        faceSupported("Name:Test Sac\nManaCost:1 B\nTypes:Sorcery\nA:SP$ SacrificeAll | Defined$ Remembered\n"));
}
