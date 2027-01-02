/** @file t5_repl_prevent_filters_test.cpp
 *  @brief t5b-repl-prevent-filters: the filter words a `Event$ DamageDone` prevention line may carry
 *         (`ActiveZones$` and the `NamedCard` source / target form) and the `ReplaceDamage` shield bodies
 *         whose amount is a named SVar. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
EffectStaticSpec parseEffect(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

ReplacementSpec parseLine(const QString &line, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.svars = svars;
    return ReplacementSpec::parse(face, ScriptAbility::parse(line));
}
} // namespace

// ActiveZones$ names the source permanent's zone (Battlefield) as often as the Effect's own (Command): both are read.
TEST(TrainT5bReplPreventFilters, ActiveZonesBattlefieldOnAnEffectLine)
{
    const EffectStaticSpec spec =
        parseEffect("DB$ Effect | ReplacementEffects$ RP",
                    {{"RP", "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True"}});
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(TrainT5bReplPreventFilters, ActiveZonesCommandOnAnEffectLineStaysSupported)
{
    const EffectStaticSpec spec =
        parseEffect("DB$ Effect | ReplacementEffects$ RP",
                    {{"RP", "Event$ DamageDone | ActiveZones$ Command | ValidTarget$ Player | Prevent$ True"}});
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
}

TEST(TrainT5bReplPreventFilters, ActiveZonesBothZonesAreSupported)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield,Command | ValidTarget$ Player | Prevent$ True");
    EXPECT_TRUE(spec.prevention().permanentSupported()) << spec.prevention().permanentReasons.join(",").toStdString();
}

TEST(TrainT5bReplPreventFilters, ActiveZonesOfAnotherZoneStaysManual)
{
    const EffectStaticSpec spec =
        parseEffect("DB$ Effect | ReplacementEffects$ RP",
                    {{"RP", "Event$ DamageDone | ActiveZones$ Graveyard | ValidTarget$ Player | Prevent$ True"}});
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:prevent:ActiveZones")))
        << spec.reasons.join(",").toStdString();
}

// NamedCard reads the holder's chosen name. A permanent's own line has that holder; an Effect's line does not.
TEST(TrainT5bReplPreventFilters, NamedCardSourceOnAPermanentLine)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ "
                  "You,Permanent.YouCtrl | ValidSource$ Card.NamedCard");
    EXPECT_TRUE(spec.prevention().permanentSupported()) << spec.prevention().permanentReasons.join(",").toStdString();
    EXPECT_FALSE(spec.prevention().anySource);
}

TEST(TrainT5bReplPreventFilters, NamedCardTargetOnAPermanentLine)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | Prevent$ True | ValidTarget$ "
                  "Permanent.NamedCard | ValidSource$ Creature");
    EXPECT_TRUE(spec.prevention().permanentSupported()) << spec.prevention().permanentReasons.join(",").toStdString();
    EXPECT_TRUE(spec.prevention().hasTargetCard);
}

TEST(TrainT5bReplPreventFilters, NamedCardSourceOnAnEffectLineStaysManual)
{
    const EffectStaticSpec spec =
        parseEffect("DB$ Effect | ReplacementEffects$ RP",
                    {{"RP", "Event$ DamageDone | Prevent$ True | ValidSource$ Card.NamedCard"}});
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("replacement:prevent:ValidSource")))
        << spec.reasons.join(",").toStdString();
}

// `withFirst Strike` is a two-word selector property; the prevention filter keeps it after dropping the zone word.
TEST(TrainT5bReplPreventFilters, FirstStrikeSourceIsSupported)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | Prevent$ True | ValidSource$ Creature.inZoneBattlefield+withFirst Strike | ValidTarget$ "
        "Creature.Self");
    EXPECT_TRUE(spec.prevention().permanentSupported()) << spec.prevention().permanentReasons.join(",").toStdString();
}

// ReplaceDamage$'s amount may be a named SVar holding the shield expression.
TEST(TrainT5bReplPreventFilters, ReplaceDamageShieldAmountHalfUp)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You,Permanent.YouCtrl | ReplaceWith$ RD | "
        "PreventionEffect$ True",
        {{"RD", "DB$ ReplaceDamage | Amount$ ShieldAmount"}, {"ShieldAmount", "ReplaceCount$DamageAmount/HalfUp"}});
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::HalfUp);
}

TEST(TrainT5bReplPreventFilters, ReplaceDamageShieldAmountMinusOne)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ RD | "
        "PreventionEffect$ True",
        {{"RD", "DB$ ReplaceDamage | Amount$ ShieldAmount"}, {"ShieldAmount", "ReplaceCount$DamageAmount/Minus.1"}});
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::PreventAllButN);
    EXPECT_EQ(spec.damageAmount().amount, 1);
}

TEST(TrainT5bReplPreventFilters, ReplaceDamageShieldAmountHalfDown)
{
    const ReplacementSpec spec = parseLine(
        "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ RD | "
        "PreventionEffect$ True",
        {{"RD", "DB$ ReplaceDamage | Amount$ ShieldAmount"}, {"ShieldAmount", "ReplaceCount$DamageAmount/HalfDown"}});
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::HalfDown);
}

TEST(TrainT5bReplPreventFilters, ReplaceDamageShieldAmountLiteral)
{
    const ReplacementSpec spec =
        parseLine("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ RD | "
                  "PreventionEffect$ True",
                  {{"RD", "DB$ ReplaceDamage | Amount$ ShieldAmount"}, {"ShieldAmount", "Number$3"}});
    ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine);
    EXPECT_EQ(spec.damageAmount().mode, ReplacementSpec::DamageAmount::PreventN);
}

// A bare DamageDone line (no Prevent$, no ReplaceWith$) is still a line the parser names.
TEST(TrainT5bReplPreventFilters, BareDamageDoneLineIsClassified)
{
    const ReplacementSpec spec = parseLine("Event$ DamageDone | ValidTarget$ Player");
    EXPECT_EQ(spec.events, int(ReplacementSpec::DamageEvent));
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_EQ(spec.label, QStringLiteral("DamageDone"));
}
