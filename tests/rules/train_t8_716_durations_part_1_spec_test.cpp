// t8-716: durations part 1. `Duration$ UntilHostLeavesPlayOrEndOfCombat` (Master of Cruelties) and `ExileOnLost$ True`
// (Surge of Salvation) on an Effect. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kNoCombatDamage = {
    {QStringLiteral("S"), QStringLiteral("Mode$ AssignNoCombatDamage | ValidCard$ Card.EffectSource")}};
const QMap<QString, QString> kPrevent = {
    {QStringLiteral("R"), QStringLiteral("Event$ DamageDone | ValidSource$ Card.Red | ActiveZones$ Battlefield | "
                                         "Prevent$ True | ValidTarget$ Creature.YouCtrl")}};

EffectStaticSpec parseEffect(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}
} // namespace

TEST(TrainT8_716Durations, HostLeavesOrEndOfCombatIsRead)
{
    const EffectStaticSpec spec =
        parseEffect(QStringLiteral("DB$ Effect | StaticAbilities$ S | Duration$ UntilHostLeavesPlayOrEndOfCombat"),
                    kNoCombatDamage);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.untilHostLeaves);
    EXPECT_TRUE(spec.untilEndOfCombat);
}

TEST(TrainT8_716Durations, HostLeavesOrEndOfCombatStaysManualForAPlayPermission)
{
    const EffectStaticSpec spec = parseEffect(
        QStringLiteral("DB$ Effect | StaticAbilities$ P | Duration$ UntilHostLeavesPlayOrEndOfCombat"),
        {{QStringLiteral("P"), QStringLiteral("Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                                              "AffectedZone$ Exile")}});
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("duration:UntilHostLeavesPlayOrEndOfCombat")))
        << spec.reasons.join(',').toStdString();
}

TEST(TrainT8_716Durations, ExileOnLostTrueIsRead)
{
    const EffectStaticSpec spec =
        parseEffect(QStringLiteral("DB$ Effect | ReplacementEffects$ R | ExileOnLost$ True"), kPrevent);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
}

TEST(TrainT8_716Durations, ExileOnLostFalseStaysManual)
{
    const EffectStaticSpec spec =
        parseEffect(QStringLiteral("DB$ Effect | ReplacementEffects$ R | ExileOnLost$ False"), kPrevent);
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("param:Effect.ExileOnLost")))
        << spec.reasons.join(',').toStdString();
}

TEST(TrainT8_716Durations, ThisTurnAndNextTurnIsRead)
{
    const EffectStaticSpec spec =
        parseEffect(QStringLiteral("DB$ Effect | StaticAbilities$ S | Duration$ ThisTurnAndNextTurn"), kNoCombatDamage);
    EXPECT_TRUE(spec.reasons.isEmpty()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.thisTurnAndNextTurn);
}

TEST(TrainT8_716Durations, UnbuiltDurationsStayManual)
{
    // UntilTargetedUntaps is read since #3900, but only for an Effect that remembers cards; this one remembers none.
    for (const char *d : {"UntilTheEndOfYourNextUpkeep", "UntilTargetedUntaps"}) {
        const EffectStaticSpec spec = parseEffect(
            QStringLiteral("DB$ Effect | StaticAbilities$ S | Duration$ ") + QLatin1String(d), kNoCombatDamage);
        EXPECT_TRUE(spec.reasons.contains(QStringLiteral("duration:") + QLatin1String(d))) << d;
    }
}

namespace
{
bool wholeCardSupported(const QString &body)
{
    const FaceSupport s =
        checkSupport(CardScript::parse(QStringLiteral("Name:Test\nManaCost:B\nTypes:Instant\n") + body).faces[0]);
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}
} // namespace

TEST(TrainT8_716Durations, SurgeShapedSpellIsSupported)
{
    EXPECT_TRUE(wholeCardSupported(
        QStringLiteral("A:SP$ Effect | ReplacementEffects$ R | ExileOnLost$ True\n"
                       "SVar:R:Event$ DamageDone | ValidSource$ Card.Red,Card.Black | ActiveZones$ Battlefield | "
                       "Prevent$ True | ValidTarget$ Creature.YouCtrl | Description$ x\n")));
}
