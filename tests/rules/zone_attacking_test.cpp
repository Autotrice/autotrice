// param:ChangeZone.Attacking (non-KW-NINJUTSU): the support check for `Attacking$ True` on a ChangeZone move onto
// the battlefield from the hand, a graveyard, a Remembered$ move or an ExiledWith$ move (rule 508.4). Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}
} // namespace

TEST(ZoneAttacking, HandPickEntersTheBattlefieldAttacking)
{
    // Strefan, Maurer Progenitor.
    const FaceSupport s = supportOf(
        "Name:Test Strefan\nManaCost:2 B B\nTypes:Legendary Creature Vampire Noble\nPT:3/3\nA:AB$ ChangeZone | "
        "Cost$ 2 B T | Origin$ Hand | Destination$ Battlefield | ChangeType$ Vampire | Tapped$ True | Attacking$ "
        "True | RememberChanged$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAttacking, GraveyardPickEntersTheBattlefieldAttacking)
{
    const FaceSupport s =
        supportOf("Name:Test Graveyard Attacker\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                  "Destination$ Battlefield | ChangeType$ Creature | Hidden$ True | Tapped$ True | Attacking$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAttacking, RememberedMoveEntersTheBattlefieldAttacking)
{
    const FaceSupport s =
        supportOf("Name:Test Remembered Attacker\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | "
                  "Destination$ Battlefield | Defined$ Remembered | Tapped$ True | Attacking$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAttacking, ExiledWithMoveEntersTheBattlefieldAttacking)
{
    const FaceSupport s =
        supportOf("Name:Test ExiledWith Attacker\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Exile | "
                  "Destination$ Battlefield | Defined$ ExiledWith | Tapped$ True | Attacking$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneAttacking, AttackingToAnythingOtherThanTheBattlefieldStaysManual)
{
    const FaceSupport s = supportOf(
        "Name:Test Bad Destination\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Hand | Destination$ "
        "Exile | ChangeType$ Creature | Attacking$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.Attacking")));
}

TEST(ZoneAttacking, TargetedReturnEntersTheBattlefieldAttacking)
{
    const FaceSupport s = supportOf(
        "Name:Test Targeted Attacker\nManaCost:2 B\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature.Other | "
        "Origin$ Graveyard | Destination$ Battlefield | Tapped$ True | Attacking$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
