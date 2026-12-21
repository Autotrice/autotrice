// Dig `Choser$ Targeted`: the targeted player picks from their own library. Made-up Forge-syntax cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool refused(const char *line, const QString &reason)
{
    const QString text =
        QStringLiteral("Name:Test Dig\nManaCost:2 U\nTypes:Instant\nA:%1\n").arg(QString::fromUtf8(line));
    const FaceSupport s = checkSupport(CardScript::parse(text).faces.value(0));
    for (const AbilitySupport &a : s.abilities) {
        if (a.reasons.contains(reason)) {
            return true;
        }
    }
    return false;
}
} // namespace

TEST(DigChoserTest, TargetedChooserIsSupported)
{
    EXPECT_FALSE(refused("AB$ Dig | Cost$ T | ValidTgts$ Player | DigNum$ 3 | ChangeNum$ 1 | Choser$ Targeted | "
                         "DestinationZone$ Library | LibraryPosition$ 0 | DestinationZone2$ Exile",
                         QStringLiteral("param:Dig.Choser")));
}

TEST(DigChoserTest, TargetedChooserMayPutIntoTheirHand)
{
    EXPECT_FALSE(refused("SP$ Dig | ValidTgts$ Player | DigNum$ 3 | ChangeNum$ 1 | Choser$ Targeted | "
                         "DestinationZone$ Hand | DestinationZone2$ Graveyard",
                         QStringLiteral("dig:targeted-destination")));
}

TEST(DigChoserTest, CasterChoiceStillRefusesTheTargetsHand)
{
    EXPECT_TRUE(refused("SP$ Dig | ValidTgts$ Player | DigNum$ 3 | ChangeNum$ 1 | DestinationZone$ Hand",
                        QStringLiteral("dig:targeted-destination")));
}

TEST(DigChoserTest, CasterChooserIsReadAndUntargetedTargetedStaysRefused)
{
    // Choser$ You is the caster, who chooses from the targeted player's library (library_look.cpp reads it).
    EXPECT_FALSE(refused("SP$ Dig | ValidTgts$ Player | DigNum$ 3 | Choser$ You | DestinationZone$ Graveyard",
                         QStringLiteral("param:Dig.Choser")));
    EXPECT_TRUE(refused("SP$ Dig | DigNum$ 3 | Choser$ Targeted | DestinationZone$ Graveyard",
                        QStringLiteral("param:Dig.Choser")));
}
