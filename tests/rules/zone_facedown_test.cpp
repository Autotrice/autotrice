// FACEDOWN: the support check for `FaceDown$ True` / `FaceDownPower$` / `FaceDownToughness$` on a `Defined$`
// ChangeZone move from a graveyard onto the battlefield (CR 708.2a): Yarus, Roar of the Old Gods; Ashcloud Phoenix.
// Scripts are made-up cards.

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

TEST(ZoneFaceDown, DefinedMoveFromGraveyardEntersFaceDown)
{
    // Ashcloud Phoenix's "FaceDown$ True | GainControl$ True" return-from-graveyard shape.
    const FaceSupport s = supportOf(
        "Name:Test Face Down Returner\nManaCost:2 R\nTypes:Creature Phoenix\nPT:3/2\nT:Mode$ ChangesZone | Origin$ "
        "Battlefield | "
        "Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigReturn\nSVar:TrigReturn:DB$ ChangeZone | "
        "Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True | "
        "GainControl$ True\n");
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.source.toStdString() << ": " << a.reasons.join(", ").toStdString();
    }
}

TEST(ZoneFaceDown, DefinedMoveFromGraveyardWithCustomPT)
{
    const FaceSupport s = supportOf(
        "Name:Test Face Down Custom PT\nManaCost:2 R\nTypes:Creature\nPT:3/2\nA:DB$ ChangeZone | Defined$ Self | "
        "Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True | FaceDownPower$ 4 | FaceDownToughness$ 4\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneFaceDown, PowerWithoutToughnessStaysManual)
{
    const FaceSupport s = supportOf(
        "Name:Test Face Down Half PT\nManaCost:2 R\nTypes:Creature\nPT:3/2\nA:DB$ ChangeZone | Defined$ Self | "
        "Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True | FaceDownPower$ 4\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.FaceDown")));
}

TEST(ZoneFaceDown, FaceDownFromBattlefieldStaysManual)
{
    // Not the Graveyard->Battlefield shape zone_handler.cpp implements; stays manual rather than overclaiming.
    const FaceSupport s = supportOf(
        "Name:Test Face Down From Battlefield\nManaCost:2 R\nTypes:Creature\nPT:3/2\nA:DB$ ChangeZone | Defined$ "
        "Self | Origin$ Battlefield | Destination$ Exile | FaceDown$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.FaceDown")));
}

TEST(ZoneFaceDown, SetTypeWithoutCreatureStaysManual)
{
    const FaceSupport s = supportOf(
        "Name:Test Face Down Set Type\nManaCost:2 R\nTypes:Creature\nPT:3/2\nA:DB$ ChangeZone | Defined$ Self | "
        "Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True | FaceDownSetType$ Artifact & Dragon\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.FaceDownSetType")));
}

TEST(ZoneFaceDown, SetTypeLandForestIsSupported)
{
    const FaceSupport s =
        supportOf("Name:Test Face Down Land\nManaCost:2 R\nTypes:Creature\nPT:3/2\nA:DB$ ChangeZone | Defined$ Self | "
                  "Origin$ Graveyard | Destination$ Battlefield | FaceDown$ True | FaceDownSetType$ Land & Forest\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].reasons.contains(QStringLiteral("param:ChangeZone.FaceDownSetType")));
}

TEST(ZoneFaceDown, TargetedFaceDownWithSetTypeIsSupported)
{
    const FaceSupport s = supportOf(
        "Name:Test Targeted Face Down\nManaCost:2 R\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Instant.YouOwn | "
        "Origin$ Graveyard | Destination$ Battlefield | TgtPrompt$ Select target instant card | FaceDown$ True | "
        "FaceDownPower$ 3 | FaceDownToughness$ 3 | FaceDownSetType$ Artifact & Creature\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}

TEST(ZoneFaceDown, TargetedFaceDownFromExileStaysManual)
{
    const FaceSupport s =
        supportOf("Name:Test Exile Face Down\nManaCost:2 R\nTypes:Sorcery\nA:SP$ ChangeZone | ValidTgts$ Creature | "
                  "Origin$ Exile | Destination$ Battlefield | TgtPrompt$ Select target card | FaceDown$ True\n");
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
