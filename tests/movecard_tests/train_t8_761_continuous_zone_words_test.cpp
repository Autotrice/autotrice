// T8-761: Continuous statics that name `AffectedZone$ All` / `EffectZone$ All`.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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

TEST(T8_761ContinuousZoneWords, UnwalkedEffectZoneStillRefused)
{
    EXPECT_TRUE(supportOf("S:Mode$ Continuous | Affected$ Creature | AddAbility$ ABBoast | EffectZone$ Library\n"
                          "SVar:ABBoast:AB$ PutCounter | Cost$ 1 | CounterType$ P1P1 | CounterNum$ 1")
                    .vetoed);
    const FaceSupport s = supportOf("S:Mode$ Continuous | EffectZone$ Library | Affected$ Creature | "
                                    "AddAbility$ ABBoast\n"
                                    "SVar:ABBoast:AB$ PutCounter | Cost$ 1 | CounterType$ P1P1 | CounterNum$ 1");
    EXPECT_TRUE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")) ||
                s.vetoReasons.contains(QStringLiteral("param:Continuous.EffectZone")))
        << s.vetoReasons.join(",").toStdString();
}

namespace
{
FaceSupport supportOfCard(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text) + QLatin1Char('\n')).faces[0]);
}
} // namespace

TEST(T8_761ContinuousZoneWords, GlitchGhostSurveyorGraveyardHostedGrantStaysRefused)
{
    const FaceSupport s = supportOfCard(
        "Name:Glitch Ghost Surveyor\nManaCost:2 U\nTypes:Creature Spirit Scout\nPT:2/2\nK:Flying\n"
        "K:Start your engines\n"
        "S:Mode$ Continuous | EffectZone$ Graveyard | AffectedZone$ Graveyard | Affected$ Card.Self | "
        "Condition$ MaxSpeed | AddAbility$ ABDraw\n"
        "SVar:ABDraw:AB$ Draw | PrecostDesc$ Max speed - | Cost$ 3 ExileFromGrave<1/CARDNAME/this card> | "
        "ActivationZone$ Graveyard | Secondary$ True | SpellDescription$ Draw a card.");
    // The gap is the Graveyard-zone AddAbility$ grant (no server reader); the walked host zone is no reason of its own.
    EXPECT_TRUE(s.vetoed);
    EXPECT_FALSE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << s.vetoReasons.join(",").toStdString();
}

TEST(T8_761ContinuousZoneWords, DakkonAvatarCommandHostedHandGrantStaysRefused)
{
    const FaceSupport s = supportOfCard(
        "Name:Dakkon Blackblade Avatar\nManaCost:no cost\nTypes:Vanguard\nHandLifeModifier:+1/+0\n"
        "S:Mode$ Continuous | EffectZone$ Command | AffectedZone$ Hand | Affected$ Card.nonColorless+YouOwn | "
        "AddAbility$ STPlayLand\n"
        "SVar:STPlayLand:ST$ PlayLandVariant | Cost$ 0 | Clone$ BasicLand | SorcerySpeed$ True | "
        "ActivationZone$ Hand | SpellDescription$ Play it.");
    // A hand-zone PlayLandVariant grant has no server reader.
    EXPECT_TRUE(s.vetoed);
    EXPECT_FALSE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << s.vetoReasons.join(",").toStdString();
}

TEST(T8_761ContinuousZoneWords, BesiegedVikingVillageBoastGrantStaysRefused)
{
    const FaceSupport s = supportOfCard(
        "Name:Besieged Viking Village\nManaCost:no cost\nTypes:Plane Earth\n"
        "S:Mode$ Continuous | Affected$ Creature | EffectZone$ Command | AddAbility$ ABBoast\n"
        "SVar:ABBoast:AB$ PutCounter | Cost$ 1 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Boast$ True\n"
        "T:Mode$ ChaosEnsues | TriggerZones$ Command | Execute$ TrigPutCounter\n"
        "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Creature.YouCtrl+attackedThisTurn | CounterType$ "
        "Indestructible | "
        "CounterNum$ 1");
    // A Boast PutCounter grant has no server reader (Planechase plane, shelved).
    EXPECT_TRUE(s.vetoed);
}

TEST(T8_761ContinuousZoneWords, UnrunGrantNamesItsOwnGapNotTheWalkedHostZone)
{
    // The command zone is a zone the walk hosts from; what refuses these lines is the granted ability, so the
    // host zone is not named as a second reason. The card stays refused.
    const FaceSupport s = supportOfCard(
        "Name:Besieged Viking Village\nManaCost:no cost\nTypes:Plane Earth\n"
        "S:Mode$ Continuous | Affected$ Creature | AddAbility$ ABBoast | EffectZone$ Command\n"
        "SVar:ABBoast:AB$ PutCounter | Cost$ 1 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Boast$ True");
    EXPECT_TRUE(s.vetoed);
    EXPECT_FALSE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")));
}

TEST(T8_761ContinuousZoneWords, ZoneBeforeGrantIsNoSecondReason)
{
    // Param order must not matter: EffectZone$ read before AddAbility$ is still no reason of its own.
    const FaceSupport s = supportOfCard(
        "Name:Besieged Viking Village\nManaCost:no cost\nTypes:Plane Earth\n"
        "S:Mode$ Continuous | EffectZone$ Command | Affected$ Creature | AddAbility$ ABBoast\n"
        "SVar:ABBoast:AB$ PutCounter | Cost$ 1 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | Boast$ True");
    EXPECT_TRUE(s.vetoed);
    EXPECT_FALSE(s.vetoReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << s.vetoReasons.join(",").toStdString();
}
