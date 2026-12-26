/** @file t8_843_continuous_param_keys_test.cpp
 *  @brief `ManaConversion$` on a `GainsAbilitiesOf$` static: Drana and Linvala / Scheming Fence ("you may spend mana
 *         as though it were mana of any color to activate those abilities"). Scripts are made-up copies.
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

TEST(ContinuousParamKeys843, ManaConversionBesideGainedAbilitiesIsRead)
{
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOf$ Creature.OppCtrl | GainsValidAbilities$ Activated | "
                                 "ManaConversion$ AnyType->AnyColor"),
              "");
    EXPECT_EQ(reasonsOf(kGains + "GainsAbilitiesOfDefined$ ChosenCard | GainsValidAbilities$ Activated.!Loyalty | "
                                 "ManaConversion$ AnyType->AnyColor"),
              "");
    const rules::CardFace face = faceOf(kGains + "GainsAbilitiesOf$ Creature | ManaConversion$ AnyType->AnyColor");
    const rules::GainedAbilities gains = rules::GainedAbilities::parse(face.statics.value(0), face);
    EXPECT_TRUE(gains.supported());
    EXPECT_EQ(gains.manaConversion, QStringLiteral("AnyType->AnyColor"));
}

TEST(ContinuousParamKeys843, AnUnreadableConversionStaysManual)
{
    const std::string reasons = reasonsOf(kGains + "GainsAbilitiesOf$ Creature | ManaConversion$ Nonsense");
    EXPECT_NE(reasons.find("ManaConversion"), std::string::npos) << reasons;
}

} // namespace
