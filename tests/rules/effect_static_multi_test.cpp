/** @file effect_static_multi_test.cpp
 *  @brief `DB$ Effect` with several statics, `Duration$ UntilEndOfCombat`, and links without statics. Made-up lines.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars{
    {"Force", "Mode$ MustAttack | ValidCreature$ Card.IsRemembered"},
    {"Keep", "Mode$ CantAttack | ValidCard$ Creature.IsRemembered | Target$ You,Planeswalker.YouCtrl"},
    {"Cheaper", "Mode$ ReduceCost | ValidCard$ Card | Type$ Spell | Activator$ You | Amount$ 1"},
    {"Odd", "Mode$ NoSuchMode"},
    {"Cast", "Mode$ Continuous | Affected$ Card.IsRemembered | MayPlay$ True | AffectedZone$ Exile"},
    {"Redirect", "Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Missing"},
};

EffectStaticSpec parse(const QString &link)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), kSvars);
}
} // namespace

TEST(EffectStaticMultiTest, SeveralSupportedStaticsAreSupported)
{
    const EffectStaticSpec spec =
        parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Force,Keep | Duration$ UntilEndOfCombat");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_EQ(spec.statics, (QStringList{"Force", "Keep"}));
    EXPECT_TRUE(spec.untilEndOfCombat);
}

TEST(EffectStaticMultiTest, OneUnsupportedStaticKeepsTheLinkManualWithItsOwnReason)
{
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Force,Odd");
    EXPECT_EQ(spec.reasons, QStringList{"static:mode.NoSuchMode"});
}

TEST(EffectStaticMultiTest, PlayPermissionCannotEndWithCombat)
{
    EXPECT_TRUE(parse("DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ Cast | Duration$ UntilEndOfCombat")
                    .reasons.contains("duration:UntilEndOfCombat"));
}

TEST(EffectStaticMultiTest, RejectedReplacementOnlyLinkIsNotAStaticCount)
{
    const EffectStaticSpec spec = parse("DB$ Effect | ReplacementEffects$ Redirect");
    EXPECT_FALSE(spec.supported());
    EXPECT_FALSE(spec.reasons.isEmpty());
    EXPECT_FALSE(spec.reasons.contains("static:count"));
}

TEST(EffectStaticMultiTest, LinkWithNothingToHoldIsStillAStaticCount)
{
    EXPECT_EQ(parse("DB$ Effect | Duration$ Permanent").reasons, QStringList{"static:count"});
}

TEST(EffectStaticMultiTest, ForgetOnCastSelectorsParseAndKeepTheSelector)
{
    for (const char *selector : {"Card.YouCtrl", "Card.nonCreature+YouCtrl", "Instant.YouCtrl,Sorcery.YouCtrl",
                                 "Card.ChosenType+YouCtrl", "Creature.YouCtrl"}) {
        const EffectStaticSpec spec =
            parse(QString("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ %1").arg(selector));
        EXPECT_EQ(spec.reasons, QStringList{}) << selector;
        EXPECT_EQ(spec.forgetOnCast, QString(selector));
    }
}

TEST(EffectStaticMultiTest, ForgetOnCastFalseIsOrdinary)
{
    const EffectStaticSpec spec = parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ False");
    EXPECT_EQ(spec.reasons, QStringList{});
    EXPECT_TRUE(spec.forgetOnCast.isEmpty());
}

TEST(EffectStaticMultiTest, ForgetOnCastRememberedSelectorStaysManual)
{
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.IsRemembered")
                    .reasons.contains("param:Effect.ForgetOnCast.IsRemembered"));
}

TEST(EffectStaticMultiTest, ForgetOnCastWithATargetOrDurationStaysManual)
{
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | Duration$ Permanent")
                    .reasons.contains("param:Effect.ForgetOnCast.shape"));
    EXPECT_TRUE(parse("DB$ Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | ValidTgts$ Creature")
                    .reasons.contains("param:Effect.ForgetOnCast.shape"));
}
