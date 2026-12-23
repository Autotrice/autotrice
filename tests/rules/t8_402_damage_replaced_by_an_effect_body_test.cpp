// T8-402: an Effect-held `DamageDone` redirect to the damage source's controller (Mirror Strike, Reverberation).
// The line is planned when the source is the set the Effect remembers: the server reads that player from the
// damage itself. Made-up scripts in the shape the Forge cards use.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
EffectStaticSpec effectOf(const QMap<QString, QString> &svars, const QString &link = QString())
{
    return EffectStaticSpec::parse(
        ScriptAbility::parse(link.isEmpty() ? QStringLiteral("DB$ Effect | ReplacementEffects$ DamageEvent | "
                                                             "RememberObjects$ Targeted | ExileOnMoved$ Battlefield")
                                            : link),
        svars);
}

const QString kMirrorStrike =
    QStringLiteral("Event$ DamageDone | ValidSource$ Creature.IsRemembered | ValidTarget$ You | "
                   "ReplaceWith$ MirrorStrikeDmg | IsCombat$ True | DamageTarget$ ReplacedSourceController");
const QString kMirrorStrikeBody =
    QStringLiteral("DB$ ReplaceEffect | VarName$ Affected | VarValue$ ReplacedSourceController | VarType$ Player");
} // namespace

// Mirror Strike: the remembered creature's damage to you is dealt to its controller instead.
TEST(T8_402DamageReplacedByAnEffectBody, EffectHeldRedirectToSourceControllerIsSupported)
{
    const QMap<QString, QString> svars{{"DamageEvent", kMirrorStrike}, {"MirrorStrikeDmg", kMirrorStrikeBody}};
    const EffectStaticSpec effect = effectOf(svars);
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
    EXPECT_TRUE(effect.replacements.contains(QStringLiteral("DamageEvent")));
}

// Reverberation: a redirect with no victim filter is not read yet (the body parser needs a named victim).
TEST(T8_402DamageReplacedByAnEffectBody, EffectHeldRedirectWithoutVictimStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered | ReplaceWith$ SelflessDmg | "
                        "DamageTarget$ ReplacedSourceController")},
        {"SelflessDmg", kMirrorStrikeBody}};
    const EffectStaticSpec effect = effectOf(svars);
    EXPECT_FALSE(effect.supported());
    EXPECT_TRUE(effect.reasons.contains(QStringLiteral("replacement:DamageDone.body:ReplaceEffect")))
        << effect.reasons.join(",").toStdString();
}

// A redirect to the source's controller whose source is not the remembered set has no source to read: manual.
TEST(T8_402DamageReplacedByAnEffectBody, SourceControllerRedirectWithoutRememberedSourceStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent", QStringLiteral("Event$ DamageDone | ValidSource$ Creature | ValidTarget$ You | "
                                       "ReplaceWith$ MirrorStrikeDmg | DamageTarget$ ReplacedSourceController")},
        {"MirrorStrikeDmg", kMirrorStrikeBody}};
    const EffectStaticSpec effect = effectOf(svars);
    EXPECT_FALSE(effect.supported());
    EXPECT_TRUE(effect.reasons.contains(QStringLiteral("replacement:DamageDone")))
        << effect.reasons.join(",").toStdString();
}
