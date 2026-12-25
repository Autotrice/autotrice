// T8-761: Continuous statics that name `AffectedZone$ All` / `EffectZone$ All`.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

using namespace rules;

namespace
{
FaceSupport supportOf(const char *lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 G\nTypes:Creature Human\nPT:2/2\n") +
                         QString::fromLatin1(lines) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]);
}
} // namespace

TEST(T8_761ContinuousZoneWords, AllColoursOnItselfHostedFromAllZonesIsSupported)
{
    const FaceSupport s = supportOf(
        "S:Mode$ Continuous | EffectZone$ All | Affected$ Card.Self | CharacteristicDefining$ False | SetColor$ All\n"
        "S:Mode$ Continuous | Affected$ Card.YouCtrl+MultiColor+wasCast | AffectedZone$ Stack | AddKeyword$ Convoke");
    EXPECT_EQ(s.vetoReasons.join(",").toStdString(), "");
    EXPECT_FALSE(s.vetoed);
}

TEST(T8_761ContinuousZoneWords, AllZoneHostStillRefusedWhenItChangesOtherCards)
{
    // Hosted from a graveyard, a line on other permanents would apply there in Forge; the server hosts from the
    // battlefield only.
    EXPECT_TRUE(
        supportOf("S:Mode$ Continuous | EffectZone$ All | Affected$ Creature.YouCtrl | SetColor$ Green").vetoed);
    // A zone word naming more than the battlefield stays refused.
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | EffectZone$ All | Affected$ Card.Self | AffectedZone$ Hand | "
                          "SetColor$ All")
                    .vetoed);
}
