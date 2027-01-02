/** @file t5_repl_dmg_redirect_test.cpp
 *  @brief t5b-repl-dmg-redirect: an Effect's once-only DamageDone redirect line
 *         (`DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card`) is planned by the
 *         server's damage body path, and a redirect the Effect can't find a destination for stays manual.
 *         Uses made-up scripts in the shapes the Forge cards use.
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
EffectStaticSpec effectOf(const QMap<QString, QString> &svars, const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

ReplacementSpec specOf(const QMap<QString, QString> &svars, const QString &line)
{
    CardFace scratch;
    scratch.svars = svars;
    return ReplacementSpec::parse(scratch, ScriptAbility::parse(line));
}

const QString kExileTail = QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");
} // namespace

// Gideon's Sacrifice: the Effect remembers the chosen permanent; damage to you and permanents you control is dealt
// to it instead. The line sits on an Effect (ActiveZones$ Command).
TEST(DamageRedirectSpec, EffectRememberedDestinationIsPlanned)
{
    const QMap<QString, QString> svars{
        {"DamageEvent", "Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ "
                        "GideonSac | DamageTarget$ Remembered"},
        {"GideonSac", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"}};
    const ReplacementSpec spec = specOf(svars, svars.value("DamageEvent"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::Remembered);
    EXPECT_TRUE(spec.damageBody().filter.targetYou);
    const EffectStaticSpec effect = effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent | "
                                                    "RememberObjects$ ChosenCard");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
    EXPECT_TRUE(effect.replacements.contains(QStringLiteral("DamageEvent")));
}

// Saving Grace: the same redirect without ActiveZones (the Effect's line) to an enchanted creature.
TEST(DamageRedirectSpec, EffectRememberedDestinationWithoutActiveZonesIsPlanned)
{
    const QMap<QString, QString> svars{
        {"SavingGraceDamage", "Event$ DamageDone | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ SavingGraceDmg | "
                              "DamageTarget$ Remembered"},
        {"SavingGraceDmg", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"}};
    const ReplacementSpec spec = specOf(svars, svars.value("SavingGraceDamage"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::Remembered);
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ SavingGraceDamage | RememberObjects$ Enchanted");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

// The destination is the remembered set: with nothing remembered the line can never apply, so it stays manual.
TEST(DamageRedirectSpec, EffectRememberedDestinationWithoutASetStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent", "Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You | ReplaceWith$ GideonSac | "
                        "DamageTarget$ Remembered"},
        {"GideonSac", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"}};
    const EffectStaticSpec effect = effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent");
    EXPECT_FALSE(effect.supported());
    EXPECT_TRUE(effect.reasons.contains(QStringLiteral("replacement:remembered")))
        << effect.reasons.join(",").toStdString();
}

// A redirect to the Effect's own card (Daughter of Autumn style) is planned: the run deals it there.
TEST(DamageRedirectSpec, EffectSelfDestinationIsSupported)
{
    const QMap<QString, QString> svars{
        {"DamageEvent", "Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You | ReplaceWith$ Send | "
                        "DamageTarget$ EffectSource"},
        {"Send", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ EffectSource | VarType$ Card"}};
    const ReplacementSpec spec = specOf(svars, svars.value("DamageEvent"));
    EXPECT_EQ(spec.damageBody().api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::Holder);
    const EffectStaticSpec effect = effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

// A chosen-source redirect keeps the chosen card as the effect's imprint. A link that already imprints something else
// has no place for it and stays manual.
TEST(DamageRedirectSpec, ChosenSourceRedirectKeepsTheSourceAsImprint)
{
    const QMap<QString, QString> svars{
        {"SelflessDamage",
         "Event$ DamageDone | ValidTarget$ You | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard "
         "| ReplaceWith$ SelflessDmg | DamageTarget$ Remembered"},
        {"SelflessDmg", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Remembered | VarType$ Card"},
        {"ExileEffect", kExileTail}};
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ SelflessDamage | RememberObjects$ Remembered");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
    EXPECT_EQ(effect.imprintObjects, QStringLiteral("ChosenCard"));

    const EffectStaticSpec imprinting = effectOf(
        svars, "DB$ Effect | ReplacementEffects$ SelflessDamage | RememberObjects$ Remembered | ImprintCards$ Self");
    EXPECT_FALSE(imprinting.supported());
    EXPECT_TRUE(imprinting.reasons.contains(QStringLiteral("replacement:chosen-source-imprint")))
        << imprinting.reasons.join(",").toStdString();
}

// A permanent's own redirect to an attached card (Pariah: `DamageTarget$ Enchanted`): t6-repl-dmg-redirect planned it.
TEST(DamageRedirectSpec, PermanentEnchantedDestinationIsPlanned)
{
    const QMap<QString, QString> svars{
        {"DmgEnchanted", "DB$ ReplaceEffect | VarName$ Affected | VarValue$ Enchanted | VarType$ Card"}};
    const ReplacementSpec spec =
        specOf(svars, QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ "
                                     "DmgEnchanted | DamageTarget$ Enchanted"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody().redirectTo, ReplacementSpec::DamageBody::AttachedTo);
}
