/** @file grant_rest_test.cpp
 *  @brief GRANTED-ABILITIES-REST: `GainsAbilitiesOf$`, `SetColor$` beside a grant, `Secondary$` and activation gates on
 *         granted lines; every shape the server doesn't run keeps a reason.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

rules::CardFace faceOf(const QString &body)
{
    return rules::CardScript::parse(QStringLiteral("Name:Test Grantor\nManaCost:2\nTypes:Creature Ooze\nPT:1/1\n") +
                                    body)
        .faces.value(0);
}

std::string reasonsOf(const QString &body)
{
    return rules::checkSupport(faceOf(body)).vetoReasons.join(QLatin1Char(';')).toStdString();
}

const QString kGains = QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | ");

TEST(GainedAbilitiesParse, RunsOnReadableZonesAndSelectors)
{
    for (const char *rest :
         {"GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Graveyard", "GainsAbilitiesOf$ Artifact.YouOwn",
          "GainsAbilitiesOf$ Creature.Other+counters_GE1_P1P1", "GainsAbilitiesOf$ Creature.Legendary+YouCtrl",
          "GainsAbilitiesOf$ Card.counters_GE1_BRAIN | GainsAbilitiesOfZones$ Exile",
          "GainsAbilitiesOf$ Land | GainsAbilitiesOfZones$ Battlefield,Graveyard",
          "GainsAbilitiesOf$ Creature | IsPresent$ Swamp.YouCtrl",
          "GainsAbilitiesOf$ Creature.YouCtrl+!sharesNameWith Self",
          "GainsAbilitiesOf$ Creature.YouCtrl+!sharesNameWith Targeted",
          "GainsAbilitiesOf$ Planeswalker.Other | GainsValidAbilities$ Activated.Loyalty",
          "GainsAbilitiesOfDefined$ Self", "GainsAbilitiesOfDefined$ ChosenCard"}) {
        EXPECT_EQ(reasonsOf(kGains + rest), "") << rest;
    }
    EXPECT_EQ(reasonsOf("S:Mode$ Continuous | Affected$ Creature.YouCtrl | GainsAbilitiesOf$ Land"), "");
    const rules::CardFace face = faceOf(kGains + "GainsAbilitiesOf$ Creature");
    EXPECT_EQ(rules::GainedAbilities::parse(face.statics.value(0), face).zones, QStringList("Battlefield"));
}

TEST(GainedAbilitiesParse, EveryOtherFormStaysManual)
{
    const QList<QPair<const char *, const char *>> cases = {
        // The cards exiled with the source are only looked for in exile (below), not on the battlefield.
        {"GainsAbilitiesOf$ Creature.ExiledWithSource", "valid:Creature.ExiledWithSource"},
        {"GainsAbilitiesOf$ Creature.ExiledWithSource | GainsAbilitiesOfZones$ Graveyard",
         "valid:Creature.ExiledWithSource"},
        // Only the exact pair below is read: neither half alone, nor a narrower card.
        {"GainsAbilitiesOf$ Card.IsImprinted | GainsAbilitiesOfZones$ Exile", "valid:Card.IsImprinted"},
        {"GainsAbilitiesOf$ Creature.IsImprinted+ExiledWithSource | GainsAbilitiesOfZones$ Exile",
         "valid:Creature.IsImprinted+ExiledWithSource"},
        {"GainsAbilitiesOf$ Creature.YouCtrl | GainsAbilitiesOfZones$ Library", "zone:Library"}, // the whole library
        {"GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Graveyard,Hand", "zone:Hand"},
        {"GainsAbilitiesOf$ Creature | GainsAbilitiesLimitPerTurn$ 1",
         "static-param:Continuous.GainsAbilitiesLimitPerTurn"},
        {"GainsAbilitiesOf$ Creature | ManaConversion$ AnyType->AnyColor", "static-param:Continuous.ManaConversion"},
        {"GainsAbilitiesOfDefined$ RememberedLKI", "param:Continuous.GainsAbilitiesOfDefined"},
    };
    for (const auto &[rest, expected] : cases) {
        const std::string reasons = reasonsOf(kGains + QLatin1String(rest));
        EXPECT_NE(reasons.find(expected), std::string::npos) << rest << " -> " << reasons;
    }
    // Only the top card of a library is read.
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Creature.TopLibrary+YouCtrl | GainsAbilitiesOfZones$ Library"), "");
    // Dark Impostor: the server records what the source exiled (#2904).
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Creature.ExiledWithSource | GainsAbilitiesOfZones$ Exile"), "");
    // #2722: Myr Welder's exiled cards are the ones the source keeps as imprinted.
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Card.IsImprinted+ExiledWithSource | GainsAbilitiesOfZones$ Exile"),
              "");
    // The ChosenCard selector reads the source's chosen cards, and P/T beside a gain is its own reader: both run.
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Card.ChosenCard | GainsAbilitiesOfZones$ Exile"), "");
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Creature | AddPower$ 1"), "");
    // #2494: GainsTriggerAbsOf$ is the gain's trigger half, judged like GainsAbilitiesOf$.
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Creature | GainsTriggerAbsOf$ Creature"), "");
    EXPECT_NE(reasonsOf(kGains + "GainsAbilitiesOf$ Creature | GainsTriggerAbsOf$ Creature.ExiledWithSource")
                  .find("valid:Creature.ExiledWithSource"),
              std::string::npos);
    // A static hosted in a graveyard is walked like one on the battlefield.
    EXPECT_EQ(reasonsOf("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Graveyard | GainsAbilitiesOf$ Land"),
              "");
}

TEST(GrantRestParse, SetColorBesideAGrantRuns)
{
    const QString tail = QStringLiteral(" | AddAbility$ Kill | Condition$ Threshold\n"
                                        "SVar:Kill:AB$ Destroy | Cost$ 2 B T | ValidTgts$ Creature.Blue\n");
    const QString head =
        QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ 1 | AddToughness$ 1 | ");
    EXPECT_EQ(reasonsOf(head + "SetColor$ Black" + tail), "");
    EXPECT_NE(reasonsOf(head + "SetColor$ Plaid" + tail), "");
}

TEST(GrantRestParse, SecondaryMarkerOnAGrantedLineIsDropped)
{
    const QString grant =
        QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | AddAbility$ Shrink\nSVar:Shrink:");
    const QString line = QStringLiteral("AB$ Pump | Cost$ B T | ValidTgts$ Creature | NumAtt$ -2 | NumDef$ -2");
    EXPECT_EQ(reasonsOf(grant + line + " | Secondary$ True"), "");
    EXPECT_NE(reasonsOf(grant + line + " | Secondary$ Phyrexian Dragon Engine"), "") << "a name is not the marker";
}

TEST(GrantRestParse, ActivationGatesAndLimitsOfAGrantedLine)
{
    const QString grant = QStringLiteral("S:Mode$ Continuous | Affected$ Creature | AddAbility$ Gain\n"
                                         "SVar:Gain:AB$ GainLife | Cost$ T | LifeAmount$ 1 | ");
    EXPECT_EQ(reasonsOf(grant + "IsPresent$ Elf.YouCtrl"), "");
    EXPECT_NE(reasonsOf(grant + "IsPresent$ Elf.noSuchProperty"), "");
    EXPECT_EQ(reasonsOf(grant + "ActivationLimit$ 1"), "") << "D2 counts a granted line's activation limit";
    EXPECT_NE(reasonsOf(grant + "Activator$ Player"), "");
}

TEST(GrantRestParse, IndexedLineNamesAPrintedAbility)
{
    const rules::CardFace face =
        faceOf("A:AB$ Draw | Cost$ T | NumCards$ 1\nA:AB$ GainLife | Cost$ T | LifeAmount$ 1\n");
    EXPECT_EQ(rules::grantedAbilityLine(face, "#1").api, "GainLife");
    for (const char *bad : {"#2", "#-1", "#", "#G", "Missing"}) {
        EXPECT_FALSE(rules::grantedAbilityLine(face, bad).isValid()) << bad;
    }
}

} // namespace
