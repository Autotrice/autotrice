// T8-336 (part 2 of 4): Effect memory, Remembered and Imprinted, producer and value forms.
// Animate RememberAnimated$ / RememberTargets$, ChangeZone ImprintLast$, ChoosePlayer RememberChosen$ and
// Clone ImprintRememberedNoCleanup$. Scripts are made-up cards shaped like the ones the coverage dump reports;
// the reasons are what the dump names.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{

AnimateSpec animateSpec(const char *line, const QMap<QString, QString> &svars = {})
{
    return AnimateSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), svars);
}

CopySpec copySpec(const char *line)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(QString::fromLatin1(line)), {}, spec));
    return spec;
}

ZoneMoveSpec zoneSpec(const char *line)
{
    return ZoneMoveSpec::parse(ScriptAbility::parse(QString::fromLatin1(line)));
}

QStringList linkReasons(const char *line, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(line)), false, &svars);
}

bool has(const QStringList &reasons, const char *reason)
{
    return reasons.contains(QString::fromLatin1(reason));
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// Animate: RememberAnimated$ / RememberTargets$ are producers the later links of the resolve read as Remembered.
// ---------------------------------------------------------------------------------------------------------------

TEST(T8336EffectMemoryP2, AnimateRememberAnimatedIsAProducer)
{
    // Rise and Shine: the animated artifacts are the Remembered set a PutCounter reads.
    const AnimateSpec spec =
        animateSpec("SP$ Animate | ValidTgts$ Artifact.nonCreature+YouCtrl | Types$ Artifact,Creature | "
                    "Duration$ Permanent | Power$ 0 | Toughness$ 0 | RememberAnimated$ True");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.remembersAffected);
}

TEST(T8336EffectMemoryP2, AnimateRememberTargetsIsAProducer)
{
    // Flourishing Grapple: the animated permanent is remembered while a later link targets something else.
    const AnimateSpec spec = animateSpec("SP$ Animate | ValidTgts$ Creature.Red+OppCtrl | RemoveAllAbilities$ True | "
                                         "RememberTargets$ True | SubAbility$ DBTarget");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.remembersAffected);
}

TEST(T8336EffectMemoryP2, AnimateRememberFlagsAreOffByDefault)
{
    const AnimateSpec spec = animateSpec("SP$ Animate | ValidTgts$ Creature | Power$ 1 | Toughness$ 1");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_FALSE(spec.remembersAffected);
}

TEST(T8336EffectMemoryP2, AnimateRememberAnimatedUnreadableValueStaysManual)
{
    const AnimateSpec spec = animateSpec("SP$ Animate | ValidTgts$ Creature | RememberAnimated$ Maybe");
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("param:Animate.RememberAnimated")))
        << spec.unsupported.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, AnimateRememberTargetsChainLeavesNoRememberTargetsReason)
{
    const QMap<QString, QString> svars{
        {QStringLiteral("DBTarget"),
         QStringLiteral("DB$ TargetOnly | ValidTgts$ Creature.YouCtrl | SubAbility$ DBDamage")},
        {QStringLiteral("DBDamage"),
         QStringLiteral("DB$ DealDamage | Defined$ Remembered | NumDmg$ X | DamageSource$ ParentTarget")},
        {QStringLiteral("DBCleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True")},
        {QStringLiteral("X"), QStringLiteral("ParentTargeted$CardPower")}};
    const QStringList reasons =
        linkReasons("SP$ Animate | ValidTgts$ Creature.Red+OppCtrl | RemoveAllAbilities$ True | "
                    "IsCurse$ True | RememberTargets$ True | SubAbility$ DBTarget",
                    svars);
    EXPECT_FALSE(has(reasons, "param:Animate.RememberTargets")) << reasons.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, AnimateRememberAnimatedChainLeavesNoRememberAnimatedReason)
{
    const QMap<QString, QString> svars{
        {QStringLiteral("DBPutCounter"),
         QStringLiteral("DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 4 | SubAbility$ "
                        "DBCleanup")},
        {QStringLiteral("DBCleanup"), QStringLiteral("DB$ Cleanup | ClearRemembered$ True")}};
    const QStringList reasons =
        linkReasons("SP$ Animate | ValidTgts$ Artifact.nonCreature+YouCtrl | Types$ Artifact,Creature | "
                    "Duration$ Permanent | Power$ 0 | Toughness$ 0 | RememberAnimated$ True | SubAbility$ DBPutCounter",
                    svars);
    EXPECT_FALSE(has(reasons, "param:Animate.RememberAnimated")) << reasons.join(',').toStdString();
}

// ---------------------------------------------------------------------------------------------------------------
// Clone: ImprintRememberedNoCleanup$ keeps the copied card imprinted on the source after the resolve.
// ---------------------------------------------------------------------------------------------------------------

TEST(T8336EffectMemoryP2, CloneImprintRememberedNoCleanupIsRead)
{
    // Dermotaxi: the exiled creature is imprinted on the Vehicle, then copied for the turn.
    const CopySpec spec =
        copySpec("AB$ Clone | Cost$ tapXType<2/Creature> | Defined$ Imprinted | Duration$ UntilEndOfTurn | "
                 "ImprintRememberedNoCleanup$ True | AddTypes$ Vehicle & Artifact");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.imprintRememberedNoCleanup);
}

TEST(T8336EffectMemoryP2, CloneImprintRememberedNoCleanupDefaultsOff)
{
    const CopySpec spec = copySpec("AB$ Clone | Defined$ Imprinted | Duration$ UntilEndOfTurn");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_FALSE(spec.imprintRememberedNoCleanup);
}

TEST(T8336EffectMemoryP2, CloneImprintRememberedNoCleanupUnreadableValueStaysManual)
{
    const CopySpec spec = copySpec("AB$ Clone | Defined$ Imprinted | ImprintRememberedNoCleanup$ Sometimes");
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("value:Clone.ImprintRememberedNoCleanup")))
        << spec.unsupported.join(',').toStdString();
}

// ---------------------------------------------------------------------------------------------------------------
// ChangeZone: ImprintLast$ imprints only the last moved card.
// ---------------------------------------------------------------------------------------------------------------

TEST(T8336EffectMemoryP2, ChangeZoneImprintLastIsRead)
{
    // Duplicant: the exiled creature is imprinted as the last moved card.
    const ZoneMoveSpec spec = zoneSpec("DB$ ChangeZone | Unimprint$ True | Imprint$ True | ImprintLast$ True | "
                                       "Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_TRUE(spec.imprint);
    EXPECT_TRUE(spec.imprintLast);
    EXPECT_FALSE(spec.unsupported.contains(QStringLiteral("param:ChangeZone.ImprintLast")))
        << spec.unsupported.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, ChangeZoneImprintLastDefaultsOff)
{
    const ZoneMoveSpec spec = zoneSpec("DB$ ChangeZone | Imprint$ True | Origin$ Battlefield | "
                                       "Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_TRUE(spec.imprint);
    EXPECT_FALSE(spec.imprintLast);
}

TEST(T8336EffectMemoryP2, ChangeZoneImprintLastUnreadableValueStaysManual)
{
    const ZoneMoveSpec spec = zoneSpec("DB$ ChangeZone | Imprint$ True | ImprintLast$ Sometimes | "
                                       "Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_FALSE(spec.unsupported.isEmpty());
}

TEST(T8336EffectMemoryP2, DuplicantImprintLastChainLeavesNoImprintLastReason)
{
    // Duplicant: the targeted creature is exiled and imprinted; Unimprint is another key and may stay manual.
    const QStringList reasons =
        linkReasons("DB$ ChangeZone | Unimprint$ True | Imprint$ True | ImprintLast$ True | Origin$ Battlefield | "
                    "Destination$ Exile | ValidTgts$ Creature.!token");
    EXPECT_FALSE(has(reasons, "param:ChangeZone.ImprintLast")) << reasons.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, ChangeZoneImprintLastWithoutImprintIsRefused)
{
    // Nothing imprints, so "the last one imprinted" names nothing: the server would silently do nothing.
    const QStringList reasons = linkReasons("SP$ ChangeZone | ImprintLast$ True | ValidTgts$ Creature | "
                                            "Destination$ Exile");
    EXPECT_TRUE(has(reasons, "param:ChangeZone.ImprintLast")) << reasons.join(',').toStdString();
}

// ---------------------------------------------------------------------------------------------------------------
// ChoosePlayer: RememberChosen$ puts the chosen player in the resolve's remembered-player set.
// ---------------------------------------------------------------------------------------------------------------

TEST(T8336EffectMemoryP2, ChoosePlayerRememberChosenIsRead)
{
    const QStringList reasons = linkReasons("DB$ ChoosePlayer | Defined$ You | Choices$ Player | "
                                            "RememberChosen$ True | ChoiceTitle$ Choose a player");
    EXPECT_FALSE(has(reasons, "param:ChoosePlayer.RememberChosen")) << reasons.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, ChoosePlayerRememberChosenFeedsALaterPlayerIsRememberedChoice)
{
    // Gluntch: the second pick excludes the first chosen player.
    const QStringList reasons = linkReasons("DB$ ChoosePlayer | Defined$ You | Choices$ Player.!IsRemembered | "
                                            "RememberChosen$ True");
    EXPECT_FALSE(has(reasons, "param:ChoosePlayer.RememberChosen")) << reasons.join(',').toStdString();
    EXPECT_FALSE(has(reasons, "valid:ChoosePlayer.Choices.Player.!IsRemembered")) << reasons.join(',').toStdString();
}

TEST(T8336EffectMemoryP2, ChoosePlayerRememberChosenUnreadableValueStaysManual)
{
    const QStringList reasons =
        linkReasons("DB$ ChoosePlayer | Defined$ You | Choices$ Player | RememberChosen$ Sometimes");
    EXPECT_TRUE(has(reasons, "param:ChoosePlayer.RememberChosen")) << reasons.join(',').toStdString();
}
