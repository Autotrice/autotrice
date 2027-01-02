/** @file t8_919_split_damage_redirect_remembered_target_spec_test.cpp
 *  @brief t8-919: an Effect aimed at "any target" (creature or player) whose DamageDone line moves the next damage to
 *         its host creature on to the remembered target (Zhalfirin Crusader's shape) is read.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Zhalfirin", "Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ ZhalfirinDmg | "
                  "DamageTarget$ Remembered"},
    {"ZhalfirinDmg", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered"}};

EffectStaticSpec effectOf(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(SplitDamageRememberedTargetSpec, LineIsAReadSplitRedirect)
{
    const EffectReplacementLine read = effectReplacementLine(kSvars.value("Zhalfirin"), kSvars);
    CardFace scratch;
    scratch.svars = kSvars;
    const ReplacementSpec spec = ReplacementSpec::parse(scratch, read.line);
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::Remembered);
    EXPECT_EQ(spec.damageBody().split, 1);
}

TEST(SplitDamageRememberedTargetSpec, AnyTargetEffectIsSupported)
{
    const EffectStaticSpec effect =
        effectOf("AB$ Effect | ValidTgts$ Any | ReplacementEffects$ Zhalfirin | RememberObjects$ Targeted | "
                 "Duration$ UntilHostLeavesPlayOrEOT | ExileOnMoved$ Battlefield");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

TEST(SplitDamageRememberedTargetSpec, CreatureOnlyEffectStaysSupported)
{
    const EffectStaticSpec effect =
        effectOf("AB$ Effect | ValidTgts$ Creature | ReplacementEffects$ Zhalfirin | RememberObjects$ Targeted | "
                 "Duration$ UntilHostLeavesPlayOrEOT | ExileOnMoved$ Battlefield");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}
