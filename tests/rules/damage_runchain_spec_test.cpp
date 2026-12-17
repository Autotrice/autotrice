// C3b: DamageDone RunChain: `Event$ DamageDone | ReplaceWith$ <Mill/GainLife>` bodies that read the damage amount.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parseLine(const QString &line, const QString &svars)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nR:") + line + QLatin1Char('\n') + svars;
    const CardScript script = CardScript::parse(text);
    const CardFace &face = script.faces[0];
    return ReplacementSpec::parse(face, face.replacements.first());
}

const QString kMill =
    QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.YouCtrl | ValidTarget$ Opponent | "
                   "ReplaceWith$ Hit | PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource");
const QString kMillSvars =
    QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\nSVar:X:ReplaceCount$DamageAmount");
} // namespace

TEST(DamageRunchainSpecTest, MillEachOpponentIsAppliedAndReadsTheAmount)
{
    const ReplacementSpec spec = parseLine(kMill, kMillSvars);
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::Mill);
    EXPECT_EQ(spec.damageBody.who, ReplacementSpec::DamageBody::Opponents);
    EXPECT_EQ(spec.damageBody.multiplier, 1);
    EXPECT_TRUE(spec.damageBody.prevention);
    EXPECT_TRUE(spec.damageBody.alwaysReplace);
}

TEST(DamageRunchainSpecTest, TwiceTheAmountDoublesIt)
{
    const ReplacementSpec spec = parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X\n"
                                                                 "SVar:X:ReplaceCount$DamageAmount/Twice"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.multiplier, 2);
}

TEST(DamageRunchainSpecTest, GainLifeForTheVictimIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                                 "PreventionEffect$ True | IsCombat$ False"),
                  QStringLiteral("SVar:Hit:DB$ GainLife | Defined$ ReplacedTarget | LifeAmount$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::GainLife);
    EXPECT_EQ(spec.damageBody.who, ReplacementSpec::DamageBody::Victim);
    EXPECT_FALSE(spec.damageBody.alwaysReplace);
}

TEST(DamageRunchainSpecTest, UnsupportedBodiesStayUnsupported)
{
    // A fixed amount is not "that many".
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ 3")).kind,
              ReplacementSpec::Unsupported);
    // A body with a further link.
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Opponent | NumCards$ X | "
                                              "SubAbility$ Next\nSVar:X:ReplaceCount$DamageAmount\n"
                                              "SVar:Next:DB$ Draw"))
                  .kind,
              ReplacementSpec::Unsupported);
    // An API the slice does not run.
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Draw | Defined$ Opponent | NumCards$ X\n"
                                              "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A body that mills a chosen or unknown player.
    EXPECT_EQ(parseLine(kMill, QStringLiteral("SVar:Hit:DB$ Mill | Defined$ Targeted | NumCards$ X\n"
                                              "SVar:X:ReplaceCount$DamageAmount"))
                  .kind,
              ReplacementSpec::Unsupported);
    // Damage to any target, or to a card, is not a player-only line.
    EXPECT_EQ(
        parseLine(QStringLiteral("Event$ DamageDone | ValidTarget$ Creature | ReplaceWith$ Hit"), kMillSvars).kind,
        ReplacementSpec::Unsupported);
}

TEST(DamageRunchainSpecTest, PutCountersOnTheHolderForTheAmountIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit"),
                  QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ DEPLETION | CounterNum$ X\n"
                                 "SVar:X:ReplaceCount$DamageAmount"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_TRUE(spec.isApplied());
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::PutCounter);
    EXPECT_EQ(spec.damageBody.counterType, QStringLiteral("DEPLETION"));
    EXPECT_EQ(spec.damageBody.fixedCount, 0);
    EXPECT_EQ(spec.damageBody.multiplier, 1);
    EXPECT_FALSE(spec.damageBody.prevention);
}

TEST(DamageRunchainSpecTest, PutOneCounterPerHitIsApplied)
{
    const ReplacementSpec spec =
        parseLine(QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit | "
                                 "PreventionEffect$ True | AlwaysReplace$ True | ExecuteMode$ PerSource"),
                  QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ INCARNATION | CounterNum$ 1"));
    EXPECT_EQ(spec.kind, ReplacementSpec::DamageBodyLine);
    EXPECT_EQ(spec.damageBody.api, ReplacementSpec::DamageBody::PutCounter);
    EXPECT_EQ(spec.damageBody.fixedCount, 1);
    EXPECT_TRUE(spec.damageBody.prevention);
}

TEST(DamageRunchainSpecTest, PutCounterUnsupportedForms)
{
    const QString line =
        QStringLiteral("Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Hit");
    // Counters on someone else, or on a chosen permanent.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ You | CounterType$ OIL | "
                                             "CounterNum$ 1"))
                  .kind,
              ReplacementSpec::Unsupported);
    // A further link.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ OIL | "
                                             "CounterNum$ 1 | SubAbility$ Next\nSVar:Next:DB$ Draw"))
                  .kind,
              ReplacementSpec::Unsupported);
    // No counter type, or zero counters.
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterNum$ 1")).kind,
              ReplacementSpec::Unsupported);
    EXPECT_EQ(parseLine(line, QStringLiteral("SVar:Hit:DB$ PutCounter | Defined$ Self | CounterType$ OIL | "
                                             "CounterNum$ 0"))
                  .kind,
              ReplacementSpec::Unsupported);
}

// RX2: an Effect's once-only line with a GainLife body then the self-exile tail is judged as a plain prevention.
namespace
{
const QString kOnceLine =
    QStringLiteral("Event$ DamageDone | ValidSource$ Card.IsRemembered | ReplaceWith$ Gain | PreventionEffect$ True");
QMap<QString, QString> onceSvars(const QString &gain)
{
    return {{"Gain", gain},
            {"Exile", QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile")},
            {"X", QStringLiteral("ReplaceCount$DamageAmount")}};
}
} // namespace

TEST(DamageRunchainSpecTest, OnceEffectLineWithGainLifeBodyRetiresAndGainsLife)
{
    const EffectReplacementLine read = effectReplacementLine(
        kOnceLine, onceSvars(QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile")));
    EXPECT_TRUE(read.retiresEffect);
    EXPECT_TRUE(read.gainsLife);
    EXPECT_TRUE(read.sourceRemembered);
    CardFace face;
    const ReplacementSpec spec = ReplacementSpec::parse(face, read.line);
    ASSERT_TRUE(spec.prevention.present);
    EXPECT_TRUE(spec.prevention.supported()) << spec.prevention.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.prevention.retiresEffect);
    EXPECT_TRUE(spec.prevention.gainsLife);
}

TEST(DamageRunchainSpecTest, OnceEffectLineOtherBodiesStayUnread)
{
    // A fixed amount, another player, another API, and a body with no self-exile tail are not read.
    for (const QString &gain : {QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 3 | SubAbility$ Exile"),
                                QStringLiteral("DB$ GainLife | Defined$ Opponent | LifeAmount$ X | SubAbility$ Exile"),
                                QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ X"),
                                QStringLiteral("DB$ LoseLife | Defined$ You | LifeAmount$ X | SubAbility$ Exile")}) {
        const EffectReplacementLine read = effectReplacementLine(kOnceLine, onceSvars(gain));
        EXPECT_FALSE(read.gainsLife) << gain.toStdString();
        EXPECT_FALSE(read.retiresEffect) << gain.toStdString();
    }
}

TEST(DamageRunchainSpecTest, GainsLifeOnAPermanentsOwnLineIsRefused)
{
    const ReplacementSpec spec = parseLine(
        QStringLiteral("Event$ DamageDone | Prevent$ True | GainsLife$ True | RetiresEffect$ True"), QString());
    ASSERT_TRUE(spec.prevention.present);
    EXPECT_FALSE(spec.prevention.permanentSupported());
}
