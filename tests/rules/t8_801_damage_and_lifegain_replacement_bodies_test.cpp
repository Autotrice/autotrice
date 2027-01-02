/** @file t8_801_damage_and_lifegain_replacement_bodies_test.cpp
 *  @brief t8-801: a chosen-source prevention whose body deals the prevented damage to the source's controller
 *         (Deflecting Palm) is read as a reflecting shield. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kLine =
    QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ValidTarget$ You | "
                   "ReplaceWith$ Reflect | PreventionEffect$ True | Description$ x");
const QString kTail = QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");

ReplacementSpec parse(const QString &body, const QString &x = QStringLiteral("ReplaceCount$DamageAmount"))
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(kLine));
    face.svars.insert("Reflect", body);
    face.svars.insert("Exile", kTail);
    face.svars.insert("X", x);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kReflect = QStringLiteral(
    "DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | NumDmg$ X | SubAbility$ Exile");
} // namespace

TEST(T8801ReflectShield, PreventAndDealToTheSourcesControllerIsASupportedShield)
{
    const ReplacementSpec spec = parse(kReflect);
    EXPECT_TRUE(spec.prevention().present);
    EXPECT_TRUE(spec.prevention().chosenSource);
    EXPECT_TRUE(spec.prevention().nextOnly);
    EXPECT_TRUE(spec.prevention().reflectsToSourceController);
    EXPECT_TRUE(spec.prevention().supported());
}

TEST(T8801ReflectShield, AnotherRecipientAmountOrSourceStaysManual)
{
    QString other = kReflect;
    EXPECT_FALSE(parse(other.replace("ChosenCardController", "You")).prevention().reflectsToSourceController);
    other = kReflect;
    EXPECT_FALSE(parse(other.replace("DamageSource$ EffectSource | ", "")).prevention().reflectsToSourceController);
    EXPECT_FALSE(parse(kReflect, QStringLiteral("Count$Valid Card")).prevention().reflectsToSourceController);
    other = kReflect;
    EXPECT_FALSE(parse(other.replace("| SubAbility$ Exile", "")).prevention().reflectsToSourceController);
}

TEST(T8801ReflectShield, TheWholeCardLeavesTheCoverageDump)
{
    // The same script as the printed card, under a made-up name.
    const QString text = QStringLiteral(
        "Name:Test Palm\nManaCost:R W\nTypes:Instant\n"
        "A:SP$ ChooseSource | Choices$ Card,Emblem | AILogic$ NeedsPrevention | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrev | ConditionDefined$ ChosenCard | "
        "ConditionPresent$ Card,Emblem\n"
        "SVar:RPrev:Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ValidTarget$ You | "
        "ReplaceWith$ Reflect | PreventionEffect$ True | Description$ x\n"
        "SVar:Reflect:DB$ DealDamage | Defined$ ChosenCardController | DamageSource$ EffectSource | NumDmg$ X | "
        "SubAbility$ Exile\n"
        "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
        "SVar:X:ReplaceCount$DamageAmount\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    EXPECT_TRUE(s.vetoReasons.isEmpty()) << s.vetoReasons.join(", ").toStdString();
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(", ").toStdString();
}
