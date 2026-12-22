// t8-379: trigger parameters of the game-long counter (part 1): GameActivationLimit$ (a trigger offered only N times
// in the whole game) and OneOff$ on one trigger of an Effect that carries several. Scripts are made-up cards in Forge
// syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec parseTrigger(const char *line)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

// Acrobatic Cheerleader / Jet Collector / Pearl Collector: a Phase trigger with `GameActivationLimit$ 1` is read by
// the shared limit reader, so the mode's own unknown-parameter reason goes away.
TEST(T8379TriggerParameters, PhaseGameActivationLimitIsRead)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ Phase | Phase$ Main | PhaseCount$ 2 | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ "
        "TrigConjure | GameActivationLimit$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.gameActivationLimit, 1);
    EXPECT_EQ(spec.phase, 3);
}

// Emerald Collector: the same reader serves the Drawn mode.
TEST(T8379TriggerParameters, DrawnGameActivationLimitIsRead)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ Drawn | ValidCard$ Card.YouCtrl | Number$ 3 | TriggerZones$ Battlefield | Execute$ TrigConjure | "
        "GameActivationLimit$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.gameActivationLimit, 1);
    EXPECT_EQ(spec.drawNumber, 3);
}

// The value is a count, not only the 1 the current scripts use; a non-number stays manual like ActivationLimit$.
TEST(T8379TriggerParameters, GameActivationLimitValues)
{
    EXPECT_EQ(parseTrigger("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw | GameActivationLimit$ 2")
                  .gameActivationLimit,
              2);
    const TriggerSpec bad =
        parseTrigger("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw | GameActivationLimit$ X");
    EXPECT_EQ(bad.gameActivationLimit, 0);
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("trigger-param:Phase.GameActivationLimit")))
        << joined(bad.unsupported).toStdString();
}

// The support gate takes the reason back only for a whole-number limit (the server counts the offers).
TEST(T8379TriggerParameters, SupportGateAcceptsAWholeNumberGameActivationLimit)
{
    CardFace face;
    face.name = "Once";
    face.triggers.append(ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigLife | GameActivationLimit$ 1")));
    face.svars.insert(QStringLiteral("TrigLife"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    const FaceSupport support = checkSupport(face);
    ASSERT_EQ(support.abilities.size(), 1);
    EXPECT_TRUE(support.abilities[0].supported) << joined(support.abilities[0].reasons).toStdString();

    CardFace bad;
    bad.name = "Once X";
    bad.triggers.append(ScriptAbility::parse(
        QStringLiteral("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigLife | GameActivationLimit$ X")));
    bad.svars.insert(QStringLiteral("TrigLife"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    const FaceSupport badSupport = checkSupport(bad);
    ASSERT_EQ(badSupport.abilities.size(), 1);
    EXPECT_FALSE(badSupport.abilities[0].supported);
    EXPECT_TRUE(badSupport.abilities[0].reasons.contains(QStringLiteral("trigger-param:Phase.GameActivationLimit")))
        << joined(badSupport.abilities[0].reasons).toStdString();
}

// A game-long limit is not a per-turn one: ActivationLimit$ stays a separate count.
TEST(T8379TriggerParameters, GameActivationLimitIsNotActivationLimit)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ Phase | Phase$ Upkeep | Execute$ TrigDraw | GameActivationLimit$ 1");
    EXPECT_EQ(spec.activationLimit, 0);
    EXPECT_EQ(spec.gameActivationLimit, 1);
}

// Elkin Lair: an Effect's `Triggers$` names two triggers and only one is `OneOff$ True`. The one-off is kept per
// trigger instead of refusing the whole Effect.
TEST(T8379TriggerParameters, OneOffIsPerTriggerOfAMultiTriggerEffect)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ Phase | Phase$ End of Turn | Execute$ Act | OneOff$ True")},
        {QStringLiteral("T2"), QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ Act")},
        {QStringLiteral("Act"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | Triggers$ T1,T2")), svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("trigger-param:Phase.OneOff"))) << joined(spec.reasons).toStdString();
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.oneOffTriggers, QStringList{QStringLiteral("T1")});
    EXPECT_EQ(spec.triggers, (QStringList{QStringLiteral("T1"), QStringLiteral("T2")}));
}

// A single one-off trigger keeps working as before, and a trigger without OneOff is not marked.
TEST(T8379TriggerParameters, OneOffOnlyMarksTheTriggerThatCarriesIt)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ Act")},
        {QStringLiteral("Act"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const EffectStaticSpec spec =
        EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | Triggers$ T1")), svars);
    EXPECT_TRUE(spec.oneOffTriggers.isEmpty());
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();

    const QMap<QString, QString> oneOffSvars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ Act | OneOff$ True")},
        {QStringLiteral("Act"), QStringLiteral("DB$ Draw | NumCards$ 1")}};
    const EffectStaticSpec oneOff =
        EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | Triggers$ T1")), oneOffSvars);
    EXPECT_EQ(oneOff.oneOffTriggers, QStringList{QStringLiteral("T1")});
    EXPECT_TRUE(oneOff.reasons.isEmpty()) << joined(oneOff.reasons).toStdString();
}
