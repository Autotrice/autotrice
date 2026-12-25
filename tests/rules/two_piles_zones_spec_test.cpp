// TwoPiles over non-library piles: TwoPiles over targeted battlefield / graveyard cards.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const QString &ability, const QString &extra = QString())
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + extra;
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

// A targeted Pump, then the piles over its targets.
bool targetedPiles(const QString &twoPilesParams)
{
    return supported(QStringLiteral("Pump | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 4 | NumAtt$ 1 | "
                                    "SubAbility$ DBPiles"),
                     QStringLiteral("SVar:DBPiles:DB$ TwoPiles | ") + twoPilesParams +
                         QStringLiteral(" | ChosenPile$ DBHand | UnchosenPile$ DBGrave\n"
                                        "SVar:DBHand:DB$ GainLife | LifeAmount$ 1\n"
                                        "SVar:DBGrave:DB$ LoseLife | LifeAmount$ 1\n"));
}
} // namespace

TEST(TwoPilesZonesSpecTest, TargetedBattlefieldPilesAreSupported)
{
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent"));
}

TEST(TwoPilesZonesSpecTest, TargetedGraveyardPilesAreSupported)
{
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Graveyard | DefinedCards$ Targeted | Separator$ Opponent"));
}

TEST(TwoPilesZonesSpecTest, RememberChosenIsSupported)
{
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent | "
                              "RememberChosen$ True"));
}

TEST(TwoPilesZonesSpecTest, OtherZonesStayManual)
{
    EXPECT_FALSE(targetedPiles("Defined$ You | Zone$ Hand | DefinedCards$ Targeted | Separator$ Opponent"));
    EXPECT_FALSE(targetedPiles("Defined$ You | Zone$ Library | DefinedCards$ Targeted | Separator$ Opponent"));
}

TEST(TwoPilesZonesSpecTest, TargetedNeedsAZoneAndATargetingLink)
{
    EXPECT_FALSE(targetedPiles("Defined$ You | DefinedCards$ Targeted | Separator$ Opponent"));
    // No earlier targeted link: Targeted has nothing to read.
    EXPECT_FALSE(supported(QStringLiteral("TwoPiles | Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | "
                                          "Separator$ Opponent | ChosenPile$ DBHand\n"),
                           QStringLiteral("SVar:DBHand:DB$ GainLife | LifeAmount$ 1\n")));
}

TEST(TwoPilesZonesSpecTest, ZoneIsReadBesideRememberedCardsInTheUsualZones)
{
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Remembered | Separator$ Opponent"));
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Library | DefinedCards$ Remembered | Separator$ Opponent"));
    EXPECT_FALSE(targetedPiles("Defined$ You | Zone$ Command | DefinedCards$ Remembered | Separator$ Opponent"));
}

TEST(TwoPilesZonesSpecTest, RememberChosenFalseStaysManualAndFaceDownIsRead)
{
    EXPECT_FALSE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent | "
                               "RememberChosen$ False"));
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent | "
                              "FaceDown$ One"));
    EXPECT_TRUE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent | "
                              "FaceDown$ True"));
    // A word the server does not read stays manual rather than guessing which pile is hidden.
    EXPECT_FALSE(targetedPiles("Defined$ You | Zone$ Battlefield | DefinedCards$ Targeted | Separator$ Opponent | "
                               "FaceDown$ Bogus"));
}
