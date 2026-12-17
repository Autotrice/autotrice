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

TEST(EffectStaticMultiTest, EffectOwnerIsReadAsAPlayerReference)
{
    const auto ok = [](const char *text) {
        const EffectStaticSpec spec = parse(text);
        EXPECT_EQ(spec.reasons, QStringList{}) << text;
        return spec;
    };
    EXPECT_EQ(
        ok("SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedController | StaticAbilities$ Cheaper").ownerWord,
        QString("TargetedController"));
    EXPECT_EQ(ok("DB$ Effect | EffectOwner$ TargetedOwner | StaticAbilities$ Cheaper").ownerWord,
              QString("TargetedOwner")); // the parent link's target
    EXPECT_EQ(
        ok("DB$ Effect | EffectOwner$ Player.Opponent | Duration$ Permanent | StaticAbilities$ Cheaper").ownerWord,
        QString("Player.Opponent"));
    for (const char *word : {"TriggeredPlayer", "TriggeredActivator", "TriggeredTarget", "TriggeredDefendingPlayer"}) {
        EXPECT_EQ(
            ok(QByteArray("DB$ Effect | StaticAbilities$ Cheaper | EffectOwner$ ").append(word).constData()).ownerWord,
            QString(word));
    }
    // "Your" durations are read for the owner.
    EXPECT_TRUE(ok("SP$ Effect | ValidTgts$ Player | EffectOwner$ Targeted | Duration$ UntilYourNextTurn | "
                   "StaticAbilities$ Cheaper")
                    .ownedByTarget);
    EXPECT_EQ(ok("SP$ Effect | ValidTgts$ Creature | EffectOwner$ TargetedOwner | Duration$ UntilYourNextTurn | "
                 "StaticAbilities$ Cheaper")
                  .ownerWord,
              QString("TargetedOwner"));
}

TEST(EffectStaticMultiTest, EffectOwnerFormsTheServerCannotReadStayManual)
{
    for (const char *text :
         {"DB$ Effect | EffectOwner$ RememberedOwner | StaticAbilities$ Cheaper",
          "DB$ Effect | EffectOwner$ Nonsense | StaticAbilities$ Cheaper",
          "DB$ Effect | EffectOwner$ Player.Opponent | RememberObjects$ Remembered | StaticAbilities$ Cheaper",
          "DB$ Effect | ValidTgts$ Creature | EffectOwner$ TriggeredPlayer | StaticAbilities$ Cheaper",
          "DB$ Effect | ValidTgts$ Player | EffectOwner$ TargetedController | StaticAbilities$ Cheaper"}) {
        EXPECT_TRUE(parse(text).reasons.contains("param:Effect.EffectOwner")) << text;
    }
}

namespace
{
EffectStaticSpec parseWith(const QString &line)
{
    return EffectStaticSpec::parse(ScriptAbility::parse("DB$ Effect | StaticAbilities$ Grant"),
                                   QMap<QString, QString>{{"Grant", line}});
}
} // namespace

TEST(EffectStaticContinuousGrants, AddKeywordIsSupported)
{
    const EffectStaticSpec spec = parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Flying");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddPowerToughnessIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 2 | AddToughness$ 2");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddTypeIsSupported)
{
    const EffectStaticSpec spec = parseWith("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Artifact");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddTypeWithRemoveLandTypesIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Swamp | RemoveLandTypes$ True");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, AddHiddenKeywordCombatIsSupported)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ CARDNAME can't block.");
    EXPECT_EQ(spec.reasons, QStringList{});
}

TEST(EffectStaticContinuousGrants, UnknownHiddenKeywordStaysManual)
{
    const EffectStaticSpec spec =
        parseWith("Mode$ Continuous | Affected$ Creature.YouCtrl | AddHiddenKeyword$ Something odd");
    EXPECT_FALSE(spec.supported());
}
