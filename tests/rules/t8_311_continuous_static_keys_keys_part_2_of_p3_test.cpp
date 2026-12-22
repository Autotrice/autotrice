// Continuous static keys (part 2 of 3, part 3 of 4): `GainsTriggerAbsOf$` is the trigger half of
// `GainsAbilitiesOf$`: the printed triggered abilities of the cards its selector names are gained too.
//
// Card scripts are the real Forge ones (Koh, the Face Stealer) or made-up cards with the same shape. The
// support check is the one the coverage dump uses: no veto reason means the server runs every layer the line
// changes.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const QString &text)
{
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

QString cardText(const QString &line)
{
    return QStringLiteral("Name:Test\nManaCost:2\nTypes:Enchantment\nS:") + line + QLatin1Char('\n');
}

GainedAbilities gainsOf(const QString &line)
{
    return GainedAbilities::parse(ScriptAbility::parse(line), CardFace{});
}
} // namespace

TEST(T8_311ContinuousStaticKeysPart2, GainsTriggerAbsOfIsAKeyTheGainOwns)
{
    EXPECT_TRUE(GainedAbilities::ownsKey(QStringLiteral("GainsTriggerAbsOf")));
    const GainedAbilities gains =
        gainsOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Card.ChosenCard | "
                               "GainsTriggerAbsOf$ Card.ChosenCard | GainsAbilitiesOfZones$ Exile"));
    EXPECT_TRUE(gains.present);
    EXPECT_TRUE(gains.hasTriggersFrom);
    EXPECT_TRUE(gains.supported()) << gains.unsupported.join(',').toStdString();
}

TEST(T8_311ContinuousStaticKeysPart2, GainsTriggerAbsOfAloneMakesTheLineAGain)
{
    // The trigger half is enough on its own: no GainsAbilitiesOf$ needed.
    const GainedAbilities gains = gainsOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | "
                                                         "GainsTriggerAbsOf$ Creature.Other"));
    EXPECT_TRUE(gains.present);
    EXPECT_TRUE(gains.hasTriggersFrom);
    EXPECT_TRUE(gains.supported()) << gains.unsupported.join(',').toStdString();
}

TEST(T8_311ContinuousStaticKeysPart2, KohsLineIsRead)
{
    // Koh, the Face Stealer: the chosen exiled creature's activated and triggered abilities.
    const QString line =
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                       "GainsAbilitiesOf$ Card.ChosenCard | GainsTriggerAbsOf$ Card.ChosenCard | "
                       "GainsAbilitiesOfZones$ Exile | Description$ NICKNAME has all activated and triggered "
                       "abilities of the last chosen card.");
    const QStringList veto = vetoOf(cardText(line));
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8_311ContinuousStaticKeysPart2, AnUnreadLinkOnTheTriggerSelectorStaysManual)
{
    // Idris, Soul of the TARDIS: the exiled-with link is not recorded for these statics.
    const GainedAbilities gains =
        gainsOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | GainsAbilitiesOf$ Card.ChosenCard | "
                               "GainsTriggerAbsOf$ Card.ExiledWithSource"));
    EXPECT_FALSE(gains.supported());
    EXPECT_TRUE(gains.unsupported.contains(QStringLiteral("valid:Card.ExiledWithSource")))
        << gains.unsupported.join(',').toStdString();
}

TEST(T8_311ContinuousStaticKeysPart2, AnUnsupportedTriggerSelectorPartNamesItself)
{
    const GainedAbilities gains = gainsOf(QStringLiteral("Mode$ Continuous | AffectedDefined$ Self | "
                                                         "GainsTriggerAbsOf$ Bogus.Property"));
    EXPECT_FALSE(gains.supported());
    EXPECT_TRUE(gains.unreadKeys.contains(QStringLiteral("GainsTriggerAbsOf")));
}

TEST(T8_311ContinuousStaticKeysPart2, ATypeGrantFromACommandZoneHostIsRead)
{
    // Nyx: the type grant is hosted from the command zone, a zone the walk reads, so EffectZone$ is not a reason.
    const QStringList veto = vetoOf(cardText(
        QStringLiteral("Mode$ Continuous | EffectZone$ Command | Affected$ Creature.!token | AddType$ Enchantment")));
    EXPECT_FALSE(veto.contains(QStringLiteral("static-param:Continuous.EffectZone"))) << veto.join(',').toStdString();
}

TEST(T8_311ContinuousStaticKeysPart2, APtStaticFromTheStackKeepsItsHostZoneReason)
{
    // The walk hosts a stack static, but a P/T change on a stack card is not applied: the zone stays the reason.
    const QStringList veto = vetoOf(cardText(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | "
                                                            "AddPower$ 1 | AddToughness$ 1 | EffectZone$ Stack")));
    EXPECT_TRUE(veto.contains(QStringLiteral("static-param:Continuous.EffectZone"))) << veto.join(',').toStdString();
}
