/** @file t8_160_rest_of_effect_keys_unread_effectowner_unique_test.cpp
 *  @brief `sVars$` and `AddSVar$` on a `DB$ Effect` / `AB$ Effect` line (Lukka, Wayward Bonder emblem). Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"CreatureETB", "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl | "
                    "TriggerZones$ Command | Execute$ Dmg"},
    {"Dmg", "DB$ DealDamage | ValidTgts$ Any | NumDmg$ X | DamageSource$ TriggeredCard"},
    {"X", "TriggeredCard$CardPower"},
    {"AE", "SVar:AIPreference"},
};

testing::AssertionResult noReasons(const char *, const EffectStaticSpec &spec)
{
    return spec.reasons.isEmpty() ? testing::AssertionSuccess()
                                  : testing::AssertionFailure() << "reasons: " << spec.reasons.join(",").toStdString();
}

EffectStaticSpec parse(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(T8160EffectKeysTest, SVarsNamingAnExistingSVarIsAccepted)
{
    const EffectStaticSpec spec =
        parse("AB$ Effect | Name$ Emblem | Triggers$ CreatureETB | sVars$ Dmg | Duration$ Permanent");
    EXPECT_FALSE(spec.reasons.contains("param:Effect.sVars"));
    EXPECT_PRED_FORMAT1(noReasons, spec);
}

TEST(T8160EffectKeysTest, SVarsNamingAMissingSVarIsRefused)
{
    const EffectStaticSpec spec =
        parse("AB$ Effect | Name$ Emblem | Triggers$ CreatureETB | sVars$ Nope | Duration$ Permanent");
    EXPECT_TRUE(spec.reasons.contains("svar-missing:Nope"));
}

TEST(T8160EffectKeysTest, AddSVarIsAnAiHintAndAccepted)
{
    const EffectStaticSpec spec =
        parse("SP$ Effect | Name$ Emblem | Triggers$ CreatureETB | AddSVar$ AE | Duration$ Permanent");
    EXPECT_FALSE(spec.reasons.contains("param:Effect.AddSVar"));
    EXPECT_PRED_FORMAT1(noReasons, spec);
}
