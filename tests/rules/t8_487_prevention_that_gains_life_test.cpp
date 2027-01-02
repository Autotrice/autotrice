// T8-487: Prevention that gains life, and two rewrites to forms we run.
// - Chant of Vitu-Ghazi / Hallow: `PreventionEffect$ True | ReplaceWith$ <GainLife You = ReplaceCount$DamageAmount>`
//   with no self-exile tail is a turn-long prevention that gains life on every prevented amount.
// - Ria Ivor: the token-prevention body ends in the self-exile tail: the Effect retires after the tokens are made.
// - Soltari Guerrillas: `DB$ DealDamage | CombatDamage$ True | Defined$ Remembered | DamageSource$ Imprinted` held
//   by an Effect whose source selector is the imprinted card is the Redirect Remembered body.
// - Shadowbane: a chosen-source once-only shield that gains life only from a black source and covers two victims
//   is still manual (the per-event retirement it needs is not built).
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces[0];
}

ReplacementSpec parseLine(const QString &line, const QString &extra = QString())
{
    const CardFace face = faceOf(QStringLiteral("Name:Test\nTypes:Enchantment\n") + line + QLatin1Char('\n') + extra);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

// An Effect-held replacement: the SVar value is the Event line, read as the server reads it (effectReplacementLine)
// and then parsed like any replacement.
ReplacementSpec parseEffectLine(const QString &line, const QString &extra)
{
    const CardFace face = faceOf(QStringLiteral("Name:Test\nTypes:Enchantment\n") + extra);
    const EffectReplacementLine read = effectReplacementLine(line, face.svars);
    return ReplacementSpec::parse(face, read.line);
}
} // namespace

// Chant of Vitu-Ghazi: the GainLife body has no tail, so the shield lasts the turn and gains life every time.
TEST(PreventionThatGainsLife, GainLifeWithoutTailIsTurnLongPreventionThatGainsLife)
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test Chant\nTypes:Instant\n"
                              "SVar:RepDmg:Event$ DamageDone | ValidSource$ Creature.inZoneBattlefield | "
                              "ReplaceWith$ GainLifeYou | PreventionEffect$ True\n"
                              "SVar:GainLifeYou:DB$ GainLife | Defined$ You | LifeAmount$ X\n"
                              "SVar:X:ReplaceCount$DamageAmount\n"));
    const EffectReplacementLine read = effectReplacementLine(face.svars.value(QStringLiteral("RepDmg")), face.svars);
    EXPECT_TRUE(read.gainsLife);
    EXPECT_FALSE(read.retiresEffect); // nothing to retire: the Effect lasts the turn
    EXPECT_EQ(read.line.param(QStringLiteral("Prevent")), QStringLiteral("True"));
    EXPECT_EQ(read.line.param(QStringLiteral("GainsLife")), QStringLiteral("True"));
    EXPECT_FALSE(read.line.has(QStringLiteral("RetiresEffect")));
    EXPECT_FALSE(read.line.has(QStringLiteral("ReplaceWith")));
    const ReplacementSpec spec = ReplacementSpec::parse(face, read.line);
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.prevention().gainsLife);
    EXPECT_FALSE(spec.prevention().retiresEffect);
}

// The once-only form (a tail) keeps retiring the Effect, as before.
TEST(PreventionThatGainsLife, GainLifeWithTailStillRetires)
{
    const CardFace face =
        faceOf(QStringLiteral("Name:Test Shield\nTypes:Instant\n"
                              "SVar:RepDmg:Event$ DamageDone | ValidTarget$ You | "
                              "ReplaceWith$ GainLifeYou | PreventionEffect$ True\n"
                              "SVar:GainLifeYou:DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ ExileEffect\n"
                              "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                              "SVar:X:ReplaceCount$DamageAmount\n"));
    const EffectReplacementLine read = effectReplacementLine(face.svars.value(QStringLiteral("RepDmg")), face.svars);
    EXPECT_TRUE(read.gainsLife);
    EXPECT_TRUE(read.retiresEffect);
    const ReplacementSpec spec = ReplacementSpec::parse(face, read.line);
    EXPECT_TRUE(spec.prevention().supported());
    EXPECT_TRUE(spec.prevention().gainsLife);
    EXPECT_TRUE(spec.prevention().retiresEffect);
}

// Ria Ivor: the token body ends in the self-exile tail; the Effect is used up after the tokens are made.
TEST(PreventionThatGainsLife, TokenPreventionWithTailRetiresTheEffect)
{
    const ReplacementSpec spec = parseEffectLine(
        QStringLiteral("Event$ DamageDone | IsCombat$ True | ValidTarget$ Player | ValidSource$ Card.IsRemembered | "
                       "ReplaceWith$ CreateTokensInstead | PreventionEffect$ True"),
        QStringLiteral("SVar:CreateTokensInstead:DB$ Token | TokenAmount$ X | TokenScript$ c_1_1_mite | "
                       "TokenOwner$ You | SubAbility$ ExileEffect\n"
                       "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                       "SVar:X:ReplaceCount$DamageAmount\n"));
    EXPECT_EQ(spec.prevention().tokenScript, QStringLiteral("c_1_1_mite"));
    EXPECT_TRUE(spec.prevention().supported()) << spec.prevention().reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_TRUE(spec.prevention().retiresEffect);
}

// A token body that does something else after making the tokens is still refused.
TEST(PreventionThatGainsLife, TokenPreventionWithAnotherSubAbilityStaysManual)
{
    const ReplacementSpec spec = parseEffectLine(
        QStringLiteral("Event$ DamageDone | IsCombat$ True | ValidTarget$ Player | ValidSource$ Card.IsRemembered | "
                       "ReplaceWith$ CreateTokensInstead | PreventionEffect$ True"),
        QStringLiteral("SVar:CreateTokensInstead:DB$ Token | TokenAmount$ X | TokenScript$ c_1_1_mite | "
                       "TokenOwner$ You | SubAbility$ DrawOne\n"
                       "SVar:DrawOne:DB$ Draw | Defined$ You | NumCards$ 1\n"
                       "SVar:X:ReplaceCount$DamageAmount\n"));
    EXPECT_TRUE(spec.prevention().tokenScript.isEmpty());
}

// Soltari Guerrillas: the DealDamage body to the remembered card from the imprinted source is a redirect to it.
TEST(PreventionThatGainsLife, DealDamageToRememberedFromImprintedIsRedirect)
{
    const ReplacementSpec spec = parseEffectLine(
        QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsImprinted | ValidTarget$ Opponent | "
                       "ReplaceWith$ DamageGuerrillasCreature | IsCombat$ True"),
        QStringLiteral("SVar:DamageGuerrillasCreature:DB$ DealDamage | CombatDamage$ True | NumDmg$ GuerrillasX | "
                       "Defined$ Remembered | DamageSource$ Imprinted\n"
                       "SVar:GuerrillasX:ReplaceCount$DamageAmount\n"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::Remembered);
}

// And only when the line filters on the imprinted card the body's damage comes from.
TEST(PreventionThatGainsLife, DealDamageToRememberedNeedsTheSameImprintedSource)
{
    const ReplacementSpec spec = parseEffectLine(
        QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered | ValidTarget$ Opponent | "
                       "ReplaceWith$ DamageGuerrillasCreature | IsCombat$ True"),
        QStringLiteral("SVar:DamageGuerrillasCreature:DB$ DealDamage | CombatDamage$ True | NumDmg$ GuerrillasX | "
                       "Defined$ Remembered | DamageSource$ Imprinted\n"
                       "SVar:GuerrillasX:ReplaceCount$DamageAmount\n"));
    EXPECT_NE(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
}

// Shadowbane: a chosen-source once-only shield that gains life only from a black source and covers two victims is
// not read yet (the shield would be used up by the first victim, and the source colour gate is not a field).
TEST(PreventionThatGainsLife, ChosenSourceGainLifeGatedOnBlackStaysManual)
{
    const ReplacementSpec spec = parseLine(
        QStringLiteral("R:Event$ DamageDone | ValidTarget$ You,Creature.YouCtrl | "
                       "ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ GainLifeYou | "
                       "PreventionEffect$ True"),
        QStringLiteral("SVar:GainLifeYou:DB$ GainLife | Defined$ You | LifeAmount$ X | ConditionCheckSVar$ Y | "
                       "SubAbility$ ExileEffect\n"
                       "SVar:ExileEffect:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n"
                       "SVar:X:ReplaceCount$DamageAmount\n"
                       "SVar:Y:ReplacedSource$Valid Card.BlackSource\n"));
    EXPECT_FALSE(spec.prevention().supported());
}
