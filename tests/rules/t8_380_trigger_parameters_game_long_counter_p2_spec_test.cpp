// t8-380 p2: trigger parameters of the game-long counter (part 2): `BoonAmount$ N` on the trigger of a boon Effect
// (the boon offers N times before the Effect is spent). Scripts are made-up cards in Forge syntax; no card names are
// branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

/// The Effect link `DB$ Effect | ...` with @p extra, parsed against a face holding @p svars.
EffectStaticSpec parseEffect(const char *extra, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Effect | ") + QString::fromLatin1(extra)), svars);
}

const QString kHeal = QStringLiteral("DB$ GainLife | LifeAmount$ 1");

} // namespace

// Merfolk Tunnel-Guide: a boon whose ChangesZoneAll trigger offers a number of times. BoonAmount$ belongs to the
// boon, not to the mode, so it is read here and the mode's unknown-parameter reason goes away.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, ChangesZoneAllBoonAmountIsRead)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Destination$ "
                                             "Battlefield | TriggerZones$ Command | BoonAmount$ 3 | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec =
        parseEffect("Boon$ True | Duration$ Permanent | Triggers$ T1", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("trigger-param:ChangesZoneAll.BoonAmount")))
        << joined(spec.reasons).toStdString();
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.boonCount, 3);
}

// Mangled Soulrager: the same key on a ChangesZone trigger. Its other keys stay the mode's business.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, ChangesZoneBoonAmountIsRead)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ ChangesZone | ValidCard$ Creature.YouCtrl | Destination$ "
                                             "Battlefield | TriggerZones$ Battlefield | BoonAmount$ 12 | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec =
        parseEffect("Boon$ True | Duration$ Permanent | Triggers$ T1", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("trigger-param:ChangesZone.BoonAmount")))
        << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.boonCount, 12);
}

// The shared trigger reader takes the key for every mode (the count is the boon's), so a trigger carrying
// BoonAmount$ parses on its own.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, TriggerReaderReadsBoonAmount)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ ChangesZone | ValidCard$ Creature.YouCtrl | Destination$ Battlefield | "
                       "TriggerZones$ Battlefield | BoonAmount$ 3 | Execute$ Act")));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.boonAmount, 3);
}

// Without Boon$ True on the Effect there is no boon to spend, so the count is not taken: the Effect stays a plain
// one-time Effect (the trigger itself runs).
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, BoonAmountWithoutABoonIsNotABoonCount)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ ChangesZone | ValidCard$ Creature.YouCtrl | Destination$ "
                                             "Battlefield | TriggerZones$ Battlefield | BoonAmount$ 3 | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec = parseEffect("Triggers$ T1", svars);
    EXPECT_EQ(spec.boonCount, 1);
    EXPECT_FALSE(spec.boon);
}

// A count the server cannot read (an expression) is not accepted: the mode's unknown-parameter reason stays and
// the boon keeps its one use.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, NonNumericBoonAmountStaysManual)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ ChangesZone | ValidCard$ Creature.YouCtrl | Destination$ "
                                             "Battlefield | TriggerZones$ Battlefield | BoonAmount$ X | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec =
        parseEffect("Boon$ True | Duration$ Permanent | Triggers$ T1", svars);
    EXPECT_TRUE(spec.reasons.contains(QStringLiteral("trigger-param:ChangesZone.BoonAmount")))
        << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.boonCount, 1);
}

// A plain boon (no BoonAmount$) is a one-time boon, as before.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, BoonWithoutAmountIsOneUse)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec =
        parseEffect("Boon$ True | Duration$ Permanent | Triggers$ T1", svars);
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.boonCount, 1);
}

// The support gate reads the same: a real script-like face with a counted boon is supported, and a bad count is not.
TEST(T8380TriggerParametersGameLongCounterP2SpecTest, SupportGateReadsABoonAmount)
{
    CardFace face;
    face.name = "Three-Time Boon";
    face.abilities.append(ScriptAbility::parse(
        QStringLiteral("SP$ Effect | Boon$ True | Duration$ Permanent | Triggers$ T1")));
    face.svars.insert(QStringLiteral("T1"),
                      QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Destination$ Battlefield | "
                                     "TriggerZones$ Command | BoonAmount$ 3 | Execute$ Act"));
    face.svars.insert(QStringLiteral("Act"), kHeal);
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << joined(support.abilities[0].reasons).toStdString();

    CardFace bad = face;
    bad.name = "Bad Boon";
    bad.svars.insert(QStringLiteral("T1"),
                     QStringLiteral("Mode$ ChangesZoneAll | ValidCards$ Creature.YouCtrl | Destination$ Battlefield | "
                                    "TriggerZones$ Command | BoonAmount$ X | Execute$ Act"));
    const FaceSupport badSupport = checkSupport(bad);
    ASSERT_EQ(badSupport.abilities.size(), 1);
    EXPECT_FALSE(badSupport.abilities[0].supported);
    EXPECT_TRUE(badSupport.abilities[0].reasons.contains(QStringLiteral("trigger-param:ChangesZoneAll.BoonAmount")))
        << joined(badSupport.abilities[0].reasons).toStdString();
}
