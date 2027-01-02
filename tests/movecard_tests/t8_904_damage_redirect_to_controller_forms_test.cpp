/** @file t8_904_damage_redirect_to_controller_forms_test.cpp
 *  @brief t8-904: a damage redirect to the controller of the damage's source with no victim filter (Reverberation),
 *         and one to the controller of the damaged card (Treacherous Link). Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

using namespace rules;

namespace
{
const QString kSourceBody =
    QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | VarType$ Player");
const QString kTargetBody =
    QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedTargetController | VarType$ Player");

ReplacementSpec parseAura(const QString &line, const QString &body)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 B\nTypes:Enchantment Aura\n"
                                                               "K:Enchant:Creature\nR:") +
                                                line + QStringLiteral("\nSVar:Body:") + body + QLatin1Char('\n'));
    return ReplacementSpec::parse(script.faces[0], script.faces[0].replacements[0]);
}
} // namespace

// Reverberation: the remembered source's damage to anything goes to that source's controller.
TEST(T8_904DamageRedirectToControllerForms, VictimlessRedirectToSourceControllerIsReadForAnEffect)
{
    const QMap<QString, QString> svars{
        {"DamageEvent", QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered | ReplaceWith$ Body | "
                                       "DamageTarget$ ReplacedSourceController")},
        {"Body", kSourceBody}};
    const EffectStaticSpec effect = EffectStaticSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Effect | ReplacementEffects$ DamageEvent | "
                                            "RememberObjects$ Targeted | ExileOnMoved$ Battlefield")),
        svars);
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

// The victimless form is only for an Effect: a permanent's own line with no victim stays manual.
TEST(T8_904DamageRedirectToControllerForms, VictimlessRedirectOnAPermanentStaysManual)
{
    const ReplacementSpec spec = parseAura(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | "
                                                          "ReplaceWith$ Body | DamageTarget$ ReplacedSourceController"),
                                           kSourceBody);
    EXPECT_NE(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
}

// Treacherous Link: damage to the enchanted creature goes to the creature's controller.
TEST(T8_904DamageRedirectToControllerForms, RedirectToTheDamagedCardsControllerIsRead)
{
    const ReplacementSpec spec =
        parseAura(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.EnchantedBy | "
                                 "ReplaceWith$ Body | DamageTarget$ ReplacedTargetController"),
                  kTargetBody);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine) << spec.reason().toStdString();
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::VictimController);
    EXPECT_TRUE(spec.isApplied());
}

// The target-controller form needs a victim to name: with none it stays manual.
TEST(T8_904DamageRedirectToControllerForms, TargetControllerRedirectWithoutVictimStaysManual)
{
    const ReplacementSpec spec = parseAura(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | "
                                                          "ReplaceWith$ Body | DamageTarget$ ReplacedTargetController"),
                                           kTargetBody);
    EXPECT_NE(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
}
