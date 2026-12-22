// t8-381 p3: trigger parameters of the game-long counter (part 3): the remaining per-mode forms
// `SacrificedOnce.BoonAmount`, `SpellCast.GameActivationLimit`, `SpellCast.OneOff`,
// `TurnFaceUp.GameActivationLimit` and `Untaps.OneOff`. Scripts are made-up cards in Forge syntax; no card names are
// branched on.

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

EffectStaticSpec parseEffect(const char *extra, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ Effect | ") + QString::fromLatin1(extra)),
                                   svars);
}

const QString kHeal = QStringLiteral("DB$ GainLife | LifeAmount$ 1");

} // namespace

// Tasteful Offering: `BoonAmount$ 2` on a SacrificedOnce trigger of a boon Effect. The shared trigger reader takes
// the key for the mode, and the boon keeps the count.
TEST(T8381TriggerParametersGameLongCounterP3, SacrificedOnceBoonAmountIsRead)
{
    const TriggerSpec spec =
        parseTrigger("Mode$ SacrificedOnce | ValidCard$ Permanent | ValidPlayer$ You | TriggerZones$ Command | "
                     "BoonAmount$ 2 | Execute$ TrigSeek");
    EXPECT_FALSE(spec.unsupported.contains(QStringLiteral("trigger-param:SacrificedOnce.BoonAmount")))
        << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.boonAmount, 2);

    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ SacrificedOnce | ValidCard$ Permanent | ValidPlayer$ You | "
                                             "TriggerZones$ Command | BoonAmount$ 2 | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec effect = parseEffect("Boon$ True | Duration$ Permanent | Triggers$ T1", svars);
    EXPECT_FALSE(effect.reasons.contains(QStringLiteral("trigger-param:SacrificedOnce.BoonAmount")))
        << joined(effect.reasons).toStdString();
    EXPECT_EQ(effect.boonCount, 2);
}

// Sapphire Collector: a SpellCast trigger with `GameActivationLimit$ 1` is offered once in the whole game; the
// shared limit reader takes the key and the activations-per-turn gate stays a separate reader.
TEST(T8381TriggerParametersGameLongCounterP3, SpellCastGameActivationLimitIsRead)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ SpellCast | ValidCard$ Card.YouCtrl+nonCreature | ValidActivatingPlayer$ You | TriggerZones$ "
        "Battlefield | Execute$ TrigConjure | GameActivationLimit$ 1 | ActivatorThisTurnCast$ EQ2");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.gameActivationLimit, 1);
    EXPECT_EQ(spec.activationLimit, 0); // the game-long limit is not the per-turn one
    EXPECT_EQ(spec.castCountCompare.op, ConditionCompare::EQ);
    EXPECT_EQ(spec.castCountCompare.value, 2);
}

// Sleuth Instructor: the same game-long limit on a TurnFaceUp trigger.
TEST(T8381TriggerParametersGameLongCounterP3, TurnFaceUpGameActivationLimitIsRead)
{
    const TriggerSpec spec = parseTrigger(
        "Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigSeek | TriggerZones$ Battlefield | "
        "GameActivationLimit$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << joined(spec.unsupported).toStdString();
    EXPECT_EQ(spec.gameActivationLimit, 1);
}

// Fires of Mount Doom: `OneOff$ True` on one SpellCast trigger of an Effect is spent per trigger, so the mode's
// unknown-parameter reason goes away and the Effect keeps the one-off name.
TEST(T8381TriggerParametersGameLongCounterP3, SpellCastOneOffIsPerTriggerOfAnEffect)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ "
                                             "Spell.MayPlaySource | OneOff$ True | ValidActivatingPlayer$ You | "
                                             "Execute$ Act")},
        {QStringLiteral("T2"), QStringLiteral("Mode$ Phase | Phase$ Upkeep | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec = parseEffect("Triggers$ T1,T2", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("trigger-param:SpellCast.OneOff")))
        << joined(spec.reasons).toStdString();
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.oneOffTriggers, QStringList{QStringLiteral("T1")});
}

// Merieke Ri Berit: the same for an Untaps trigger of an Effect.
TEST(T8381TriggerParametersGameLongCounterP3, UntapsOneOffIsPerTriggerOfAnEffect)
{
    const QMap<QString, QString> svars = {
        {QStringLiteral("T1"), QStringLiteral("Mode$ Untaps | ValidCard$ Card.EffectSource | Execute$ Act | "
                                             "Secondary$ True | OneOff$ True")},
        {QStringLiteral("T2"), QStringLiteral("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ "
                                             "Card.EffectSource | Execute$ Act")},
        {QStringLiteral("Act"), kHeal}};
    const EffectStaticSpec spec = parseEffect("Triggers$ T1,T2", svars);
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("trigger-param:Untaps.OneOff")))
        << joined(spec.reasons).toStdString();
    EXPECT_TRUE(spec.reasons.isEmpty()) << joined(spec.reasons).toStdString();
    EXPECT_EQ(spec.oneOffTriggers, QStringList{QStringLiteral("T1")});
}

// A count the server cannot keep (an expression) is not accepted: the mode's unknown-parameter reason stays.
TEST(T8381TriggerParametersGameLongCounterP3, NonNumericCountsStayManual)
{
    const TriggerSpec game =
        parseTrigger("Mode$ SpellCast | ValidCard$ Card.Self | Execute$ Act | GameActivationLimit$ X");
    EXPECT_TRUE(game.unsupported.contains(QStringLiteral("trigger-param:SpellCast.GameActivationLimit")))
        << joined(game.unsupported).toStdString();
    EXPECT_EQ(game.gameActivationLimit, 0);

    const TriggerSpec boon =
        parseTrigger("Mode$ SacrificedOnce | ValidCard$ Permanent | Execute$ Act | BoonAmount$ X");
    EXPECT_TRUE(boon.unsupported.contains(QStringLiteral("trigger-param:SacrificedOnce.BoonAmount")))
        << joined(boon.unsupported).toStdString();
    EXPECT_EQ(boon.boonAmount, 0);
}

// The support gate reads the same forms: every line of a face using them is supported.
TEST(T8381TriggerParametersGameLongCounterP3, SupportGateReadsThePerModeCounts)
{
    CardFace face;
    face.name = "Per-Mode Counts";
    face.abilities.append(
        ScriptAbility::parse(QStringLiteral("SP$ Effect | Boon$ True | Duration$ Permanent | Triggers$ BoonTrig")));
    face.abilities.append(ScriptAbility::parse(QStringLiteral("SP$ Effect | Triggers$ CastTrig,UntapTrig")));
    face.triggers.append(ScriptAbility::parse(
        QStringLiteral("Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ Act | GameActivationLimit$ 1")));
    face.svars.insert(QStringLiteral("BoonTrig"),
                      QStringLiteral("Mode$ SacrificedOnce | ValidCard$ Permanent | ValidPlayer$ You | "
                                     "TriggerZones$ Command | BoonAmount$ 2 | Execute$ Act"));
    face.svars.insert(QStringLiteral("CastTrig"),
                      QStringLiteral("Mode$ SpellCast | ValidCard$ Card | OneOff$ True | Execute$ Act"));
    face.svars.insert(QStringLiteral("UntapTrig"),
                      QStringLiteral("Mode$ Untaps | ValidCard$ Card.EffectSource | OneOff$ True | Execute$ Act"));
    face.svars.insert(QStringLiteral("Act"), kHeal);
    const FaceSupport support = checkSupport(face);
    for (const AbilitySupport &ability : support.abilities) {
        EXPECT_TRUE(ability.supported) << ability.api.toStdString() << ": "
                                       << joined(ability.reasons).toStdString();
    }
}
