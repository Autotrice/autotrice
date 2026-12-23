// T8-330 (part 1 of 3): Effect memory, Remembered and Imprinted, RememberObjects.
// `ExiledCards` is the cost's exile record (Conspiracy Theorist, Primordial Mist), a delayed trigger reads the
// fighter of a Fight event (`TriggeredFighterLKICopy`, Foe-Razer Regent), and a `Spawner>`-prefixed card form reads
// the record of the trigger that spawned the delayed one (Infinite Authority). Scripts are made-up cards; the
// reasons are what the coverage dump reports.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceOf(const QString &text)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n") + text).faces[0];
}

QStringList effectReasons(const QString &line, const QString &extra = {})
{
    const CardFace face = faceOf(QStringLiteral("A:AB$ ") + line + QLatin1Char('\n') + extra);
    return EffectStaticSpec::parse(face.abilities[0], face.svars).reasons;
}

DelayedTriggerSpec delayed(const QString &remember)
{
    QMap<QString, QString> svars{
        {QStringLiteral("Delay"), QStringLiteral("DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                                 "Execute$ Act | RememberObjects$ %1")
                                      .arg(remember)},
        {QStringLiteral("Act"),
         QStringLiteral("DB$ PutCounter | Defined$ DelayTriggerRememberedLKI | CounterType$ P1P1 | CounterNum$ 2")}};
    return DelayedTriggerSpec::parse(ScriptAbility::parse(svars.value(QStringLiteral("Delay"))), svars);
}
} // namespace

TEST(T8330EffectMemoryRememberedAndImprintedRemembP1, ExiledCardsIsTheCostExileRecord)
{
    // The card exiled by the link's own cost, read later as a remembered card (Conspiracy Theorist's MayCast).
    const DefinedSpec parsed = DefinedSpec::parse(QStringLiteral("ExiledCards"));
    EXPECT_EQ(parsed.kind, DefinedSpec::ExiledWith);
    // Normalized to the spelling the resolver's cost record reads.
    EXPECT_EQ(parsed.form, QStringLiteral("Exiled"));

    const QStringList reasons = effectReasons(
        QStringLiteral("Effect | Cost$ Exile<1/Card> | RememberObjects$ ExiledCards | StaticAbilities$ ST | "
                       "ExileOnMoved$ Exile"),
        QStringLiteral("SVar:ST:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                       "MayPlay$ True\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8330EffectMemoryRememberedAndImprintedRemembP1, ExiledCardsFromAGraveyardCostIsRead)
{
    // Primordial Mist's shape: a face-down permanent exiled as the cost.
    const QStringList reasons =
        effectReasons(QStringLiteral("Effect | Cost$ Exile<1/Permanent.faceDown> | RememberObjects$ ExiledCards | "
                                     "StaticAbilities$ ST | ExileOnMoved$ Exile"),
                      QStringLiteral("SVar:ST:Mode$ Continuous | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
                                     "MayPlay$ True | Description$ You may play that card.\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(T8330EffectMemoryRememberedAndImprintedRemembP1, ExiledCardsOtherStaysManual)
{
    // `ExiledCards.Other` names the source's exile record minus the source: a different read, still manual.
    const DefinedSpec parsed = DefinedSpec::parse(QStringLiteral("ExiledCards.Other"));
    EXPECT_FALSE(parsed.isSupported());
}

TEST(T8330EffectMemoryRememberedAndImprintedRemembP1, DelayedTriggerReadsTheFighter)
{
    // Foe-Razer Regent: "whenever a creature you control fights, put two +1/+1 counters on it at the beginning of
    // the next end step". The Fight event is noted once per fighter, with it as the subject.
    const DelayedTriggerSpec spec = delayed(QStringLiteral("TriggeredFighterLKICopy"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.triggeredObject, DelayedTriggerSpec::TriggeredObject::Card);
    EXPECT_TRUE(spec.remembersCards());
}

TEST(T8330EffectMemoryRememberedAndImprintedRemembP1, SpawnerCardFormReadsTheSpawnersEvent)
{
    // Infinite Authority: the nested delayed trigger remembers the blocker of the trigger that spawned it.
    const DelayedTriggerSpec spec = delayed(QStringLiteral("Spawner>TriggeredBlocker"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.triggeredObject, DelayedTriggerSpec::TriggeredObject::Blocker);
    EXPECT_EQ(spec.rememberObjects, QStringLiteral("Spawner>TriggeredBlocker"));
}
