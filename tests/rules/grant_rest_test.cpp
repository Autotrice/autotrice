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
    for (const char *rest : {"GainsAbilitiesOf$ Creature.ExiledWithSource | GainsAbilitiesOfZones$ Exile",
                             "GainsAbilitiesOf$ Card.IsImprinted+ExiledWithSource | GainsAbilitiesOfZones$ Exile",
                             "GainsAbilitiesOf$ Card.ChosenCard | GainsAbilitiesOfZones$ Exile",
                             "GainsAbilitiesOf$ Creature.TopLibrary+YouCtrl | GainsAbilitiesOfZones$ Library",
                             "GainsAbilitiesOf$ Creature | GainsAbilitiesOfZones$ Graveyard,Hand",
                             "GainsAbilitiesOf$ Creature | GainsAbilitiesLimitPerTurn$ 1",
                             "GainsAbilitiesOf$ Creature | ManaConversion$ AnyType->AnyColor",
                             "GainsAbilitiesOf$ Creature | GainsTriggerAbsOf$ Creature",
                             "GainsAbilitiesOf$ Creature | AddPower$ 1", "GainsAbilitiesOfDefined$ RememberedLKI"}) {
        EXPECT_NE(reasonsOf(kGains + rest).find("static-param:Continuous.Gains"), std::string::npos)
            << rest << " -> " << reasonsOf(kGains + rest);
    }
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
