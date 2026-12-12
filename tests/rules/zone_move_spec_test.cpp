// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;
using Zone = ZoneMoveSpec::Zone;

static ZoneMoveSpec parseLine(const char *text)
{
    return ZoneMoveSpec::parse(ScriptAbility::parse(QString::fromLatin1(text)));
}

TEST(ZoneMoveSpec, ReanimateTargeted)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                             "TgtPrompt$ Select target creature card in a graveyard | GainControl$ True");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_FALSE(s.all);
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Graveyard});
    EXPECT_EQ(s.destination, Zone::Battlefield);
    EXPECT_TRUE(s.gainControl);
    EXPECT_FALSE(s.tapped);
}

TEST(ZoneMoveSpec, RegrowthToHand)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Card.YouOwn | "
                             "TgtPrompt$ Choose target card in your graveyard");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.destination, Zone::Hand);
    EXPECT_TRUE(s.hasDestination);
    EXPECT_FALSE(s.hasChangeNum);
}

TEST(ZoneMoveSpec, ExileAllGraveyards)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.all);
    EXPECT_EQ(s.changeType, "Card");
    EXPECT_EQ(s.destination, Zone::Exile);
}

TEST(ZoneMoveSpec, MassBounce)
{
    const auto s = parseLine("SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Hand | "
                             "SpellDescription$ Return all creatures to their owners' hands.");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.all);
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Battlefield});
    EXPECT_EQ(s.destination, Zone::Hand);
}

TEST(ZoneMoveSpec, Tutor)
{
    const auto s = parseLine("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | ChangeNum$ 1 | "
                             "Mandatory$ True | StackDescription$ SpellDescription");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Library});
    EXPECT_TRUE(s.hasChangeNum);
    EXPECT_EQ(s.changeNum, 1);
}

TEST(ZoneMoveSpec, TappedBasicLand)
{
    const auto s = parseLine("DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
                             "ChangeType$ Land.Basic | ChangeTypeDesc$ basic land");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.tapped);
    EXPECT_EQ(s.changeType, "Land.Basic");
}

TEST(ZoneMoveSpec, MultipleOriginsHiddenDefinedPosition)
{
    const auto s = parseLine("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Hand | Destination$ Library | "
                             "LibraryPosition$ -1 | Defined$ Self");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.hidden);
    ASSERT_EQ(s.origins.size(), 2);
    EXPECT_EQ(s.origins[1], Zone::Hand);
    EXPECT_EQ(s.libraryPosition, -1);
    EXPECT_TRUE(s.hasLibraryPosition);
    EXPECT_EQ(s.defined, "Self");
}

TEST(ZoneMoveSpec, AnyOriginAndUnsupported)
{
    const auto s =
        parseLine("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | Defined$ ReplacedCard");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_EQ(s.origins, QList<Zone>{Zone::Any});

    const auto bad = parseLine("SP$ ChangeZone | Origin$ Nowhere | Destination$ Hand | ChangeNum$ X | Optional$ True");
    EXPECT_TRUE(bad.unsupported.contains("zone-zone:Nowhere"));
    EXPECT_TRUE(bad.unsupported.contains("expr:ChangeZone.ChangeNum"));
    EXPECT_TRUE(bad.unsupported.contains("zone-param:Optional"));

    EXPECT_TRUE(parseLine("SP$ Draw | NumCards$ 1").unsupported.contains("api:Draw"));
    EXPECT_TRUE(parseLine("SP$ ChangeZone | Origin$ Graveyard").unsupported.contains("zone-zone:"));
}

TEST(ZoneMoveSpec, ReturnTransformedFromExile)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | "
                             "Transformed$ True | GainControl$ True | SubAbility$ DBCleanup");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.transformed);
    EXPECT_TRUE(s.gainControl);
    EXPECT_EQ(s.defined, QStringLiteral("Remembered"));
}

TEST(ZoneMoveSpec, TransformedIsNotReadForChangeZoneAll)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Exile | Destination$ Battlefield | "
                             "Transformed$ True");
    EXPECT_FALSE(s.transformed);
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("zone-param:Transformed")));
}

// Ashcloud Phoenix: "Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | Destination$ Battlefield |
// FaceDown$ True | GainControl$ True".
TEST(ZoneMoveSpec, FaceDownFromGraveyard)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                             "Destination$ Battlefield | FaceDown$ True | GainControl$ True");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.faceDown);
    EXPECT_TRUE(s.gainControl);
    EXPECT_FALSE(s.hasFaceDownPower);
    EXPECT_FALSE(s.hasFaceDownToughness);
}

// Magar of the Magic Strings / Yarus, Roar of the Old Gods: a custom face-down P/T.
TEST(ZoneMoveSpec, FaceDownWithCustomPT)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True | FaceDownPower$ 4 | FaceDownToughness$ 4");
    EXPECT_TRUE(s.unsupported.isEmpty());
    EXPECT_TRUE(s.faceDown);
    EXPECT_TRUE(s.hasFaceDownPower);
    EXPECT_EQ(s.faceDownPower, 4);
    EXPECT_TRUE(s.hasFaceDownToughness);
    EXPECT_EQ(s.faceDownToughness, 4);
}

TEST(ZoneMoveSpec, FaceDownPowerAndToughnessMustBeGivenTogether)
{
    const auto missingToughness =
        parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                  "FaceDown$ True | FaceDownPower$ 4");
    EXPECT_TRUE(missingToughness.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownPower")));

    const auto missingPower =
        parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                  "FaceDown$ True | FaceDownToughness$ 4");
    EXPECT_TRUE(missingPower.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownPower")));
}

TEST(ZoneMoveSpec, FaceDownSetTypeWithoutCreatureStaysManual)
{
    const auto s = parseLine("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True | FaceDownSetType$ Dragon");
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("param:ChangeZone.FaceDownSetType")));
}

TEST(ZoneMoveSpec, FaceDownIsNotReadForChangeZoneAll)
{
    const auto s = parseLine("DB$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Battlefield | "
                             "FaceDown$ True");
    EXPECT_FALSE(s.faceDown);
    EXPECT_TRUE(s.unsupported.contains(QStringLiteral("zone-param:FaceDown")));
}
