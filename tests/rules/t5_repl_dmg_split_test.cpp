/** @file t5_repl_dmg_split_test.cpp
 *  @brief t5b-repl-dmg-split: `ReplaceSplitDamage` damage redirects read a card victim and the `VarName$` /
 *         `DivideShield$` keys, not only a player victim with a split of 1.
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
/// Parses the Effect's line the way the server holds it: `effectReplacementLine` strips the `.IsRemembered` /
/// `.IsImprinted` held-set properties first.
ReplacementSpec specOfEffect(const QMap<QString, QString> &svars, const QString &name)
{
    const EffectReplacementLine read = effectReplacementLine(svars.value(name), svars);
    CardFace scratch;
    scratch.svars = svars;
    return ReplacementSpec::parse(scratch, read.line);
}

EffectStaticSpec effectOf(const QMap<QString, QString> &svars, const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}
} // namespace

// Nomads en-Kor and the other en-Kor: the Effect's own card is the victim, the damage goes to a remembered creature.
TEST(DamageSplitSpec, CardVictimToRememberedIsSupported)
{
    const QMap<QString, QString> svars{
        {"EnKor", "Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ EnKorDmg | DamageTarget$ "
                  "Remembered"},
        {"EnKorDmg", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered"}};
    const ReplacementSpec spec = specOfEffect(svars, "EnKor");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::Redirect);
    EXPECT_EQ(spec.damageBody.redirectTo, ReplacementSpec::DamageBody::Remembered);
    EXPECT_EQ(spec.damageBody.split, 1);
    EXPECT_TRUE(spec.damageBody.filter.hasTargetCard);
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ EnKor | RememberObjects$ Targeted | "
                        "Duration$ UntilHostLeavesPlayOrEOT");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
    EXPECT_TRUE(effect.replacements.contains(QStringLiteral("EnKor")));
}

// Eladamri / Vassal's Duty: a remembered card is the victim and the damage is dealt to you instead. The parser
// reads the body; the Effect stays manual because EffectStatic only accepts a DamageBody redirect to the
// remembered set (effect_static.cpp, another slice's file).
TEST(DamageSplitSpec, CardVictimToYouIsParsedButTheEffectStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ DamageEventDmg | DamageTarget$ You"},
        {"DamageEventDmg", "DB$ ReplaceSplitDamage | DamageTarget$ You"}};
    const ReplacementSpec spec = specOfEffect(svars, "DamageEvent");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.redirectTo, ReplacementSpec::DamageBody::Controller);
    EXPECT_TRUE(spec.damageBody.filter.hasTargetCard);
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted");
    EXPECT_FALSE(effect.supported());
    EXPECT_TRUE(effect.reasons.contains(QStringLiteral("replacement:DamageDone")))
        << effect.reasons.join(",").toStdString();
}

// Personal Incarnation: the permanent holding the Effect is the victim (EffectSource). Parsed, but the Effect is
// still manual for the same reason as above.
TEST(DamageSplitSpec, EffectSourceVictimIsParsedButTheEffectStaysManual)
{
    const QMap<QString, QString> svars{
        {"RedirectDamage", "Event$ DamageDone | ValidTarget$ Creature.EffectSource | ReplaceWith$ RedirectDmg | "
                           "DamageTarget$ You"},
        {"RedirectDmg", "DB$ ReplaceSplitDamage | DamageTarget$ You"}};
    const ReplacementSpec spec = specOfEffect(svars, "RedirectDamage");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.redirectTo, ReplacementSpec::DamageBody::Controller);
    const EffectStaticSpec effect = effectOf(svars, "DB$ Effect | ReplacementEffects$ RedirectDamage | "
                                                   "Duration$ UntilHostLeavesPlayOrEOT");
    EXPECT_FALSE(effect.supported());
}

// Daughter of Autumn: the remembered victim's damage goes to the permanent holding the Effect. Parsed, but the
// Effect is still manual for the same reason as above.
TEST(DamageSplitSpec, CardVictimToEffectSourceIsParsedButTheEffectStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ DamageEventDmg | DamageTarget$ "
         "EffectSource"},
        {"DamageEventDmg", "DB$ ReplaceSplitDamage | DamageTarget$ EffectSource"}};
    const ReplacementSpec spec = specOfEffect(svars, "DamageEvent");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.redirectTo, ReplacementSpec::DamageBody::Holder);
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted");
    EXPECT_FALSE(effect.supported());
}

// Razia: `VarName$ X` caps the redirect at X's literal number.
TEST(DamageSplitSpec, VarNameLiteralSetsTheSplit)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ Remembered"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered | VarName$ X"},
        {"X", "Number$3"}};
    const ReplacementSpec spec = specOfEffect(svars, "DamageEvent");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.split, 3);
    const EffectStaticSpec effect =
        effectOf(svars, "DB$ Effect | ReplacementEffects$ DamageEvent | RememberObjects$ Targeted");
    EXPECT_TRUE(effect.supported()) << effect.reasons.join(",").toStdString();
}

// Shining Shoal: the shield SVar is stored at resolve time, so its amount is unknown while parsing.
TEST(DamageSplitSpec, VarNameStoredAtResolveStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ Remembered"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered | VarName$ ShieldAmount"},
        {"ShieldAmount", "Number$0"}};
    EXPECT_EQ(specOfEffect(svars, "DamageEvent").kind, ReplacementSpec::Unsupported);
    QMap<QString, QString> missing = svars;
    missing.remove("ShieldAmount");
    EXPECT_EQ(specOfEffect(missing, "DamageEvent").kind, ReplacementSpec::Unsupported);
}

// `DivideShield$ True` splits one shield across the victims of an event; the one-victim plan reads the same cap.
TEST(DamageSplitSpec, DivideShieldIsRead)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ Remembered"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered | VarName$ X | DivideShield$ True"},
        {"X", "Number$2"}};
    const ReplacementSpec spec = specOfEffect(svars, "DamageEvent");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.split, 2);
    QMap<QString, QString> falseDivide = svars;
    falseDivide["Send"] = "DB$ ReplaceSplitDamage | DamageTarget$ Remembered | VarName$ X | DivideShield$ False";
    EXPECT_EQ(specOfEffect(falseDivide, "DamageEvent").kind, ReplacementSpec::Unsupported);
}

// Carom / Razia / Hazduhr: `DamageTarget$ Imprinted` still needs effect_static (owned by another slice) and the
// server's card-victim body path.
TEST(DamageSplitSpec, ImprintedDestinationStaysManual)
{
    const QMap<QString, QString> svars{
        {"CaromDamage",
         "Event$ DamageDone | ValidTarget$ Creature.IsRemembered | ReplaceWith$ CaromDmg | DamageTarget$ Imprinted"},
        {"CaromDmg", "DB$ ReplaceSplitDamage | DamageTarget$ Imprinted"}};
    EXPECT_EQ(specOfEffect(svars, "CaromDamage").kind, ReplacementSpec::Unsupported);
}

// Shining Shoal / Harm's Way: a chosen damage source is not read by the body scan.
TEST(DamageSplitSpec, ChosenSourceStaysManual)
{
    const QMap<QString, QString> svars{
        {"SplitDamage",
         "Event$ DamageDone | ActiveZones$ Command | ValidTarget$ You,Creature.YouCtrl | ValidSource$ "
         "Card.ChosenCardStrict,Emblem.ChosenCard | ReplaceWith$ Send | DamageTarget$ Remembered"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered | VarName$ X | DivideShield$ True"},
        {"X", "Number$2"}};
    EXPECT_EQ(specOfEffect(svars, "SplitDamage").kind, ReplacementSpec::Unsupported);
}

// A permanent's own line still does not take a card victim for a non-remembered destination.
TEST(DamageSplitSpec, PermanentLineCardVictimStaysManual)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Creature.Self | ReplaceWith$ Send | "
         "DamageTarget$ You"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ You"}};
    EXPECT_EQ(specOfEffect(svars, "DamageEvent").kind, ReplacementSpec::Unsupported);
}

// The player-victim split redirect keeps working.
TEST(DamageSplitSpec, PlayerVictimStillSupported)
{
    const QMap<QString, QString> svars{
        {"DamageEvent",
         "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Send | DamageTarget$ "
         "Remembered"},
        {"Send", "DB$ ReplaceSplitDamage | DamageTarget$ Remembered"}};
    EXPECT_EQ(specOfEffect(svars, "DamageEvent").kind, ReplacementSpec::DamageBodyLine);
}
