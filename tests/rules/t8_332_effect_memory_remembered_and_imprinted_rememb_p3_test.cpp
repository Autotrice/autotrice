// T8-332 (part 3 of 3): Effect memory, Remembered and Imprinted, RememberObjects.
// The delayed-trigger Execute chain reads its carried set through memory links and sweeps (Corrosive Ooze's
// Bookkeeping + DestroyAll), through a reflexive trigger (Goblin Crash Pilot) and the `Spawner>` card form (Infinite
// Authority), and an ImmediateTrigger on an entering trigger carries the entering card (Remnant of the Rising Star).
// Tatsumasa's `Remembered & ExiledCards` stays manual: the server gather it needs is in a file claimed elsewhere.
// Scripts are made-up cards; the reasons are what the coverage dump reports.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const QString kEndStep = QStringLiteral("Mode$ Phase | Phase$ End of Turn");

/// The delayed trigger @p remember sets up, whose Execute$ runs @p execute (one SVar, `Act`).
DelayedTriggerSpec delayed(const QString &remember, const QString &execute, const QMap<QString, QString> &extra = {})
{
    const QString line =
        QStringLiteral("DB$ DelayedTrigger | %1 | Execute$ Act | RememberObjects$ %2").arg(kEndStep, remember);
    QMap<QString, QString> svars{{QStringLiteral("Delay"), line}, {QStringLiteral("Act"), execute}};
    for (auto it = extra.cbegin(); it != extra.cend(); ++it) {
        svars.insert(it.key(), it.value());
    }
    return DelayedTriggerSpec::parse(ScriptAbility::parse(line), svars);
}

bool raises(const DelayedTriggerSpec &spec, const QString &reason)
{
    return spec.reasons.contains(reason);
}

CardFace faceOf(const QString &text)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature\n") + text).faces[0];
}

QStringList supportReasons(const CardFace &face)
{
    QStringList reasons;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        reasons.append(a.reasons);
    }
    return reasons;
}
} // namespace

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, DelayedExecuteMemoryLinksReadTheCarriedCards)
{
    // Corrosive Ooze: the delayed trigger remembers the blocked attacker, Bookkeeping stores it and DestroyAll sweeps
    // the Equipment attached to it. Both read the carried set through the shared readers.
    const DelayedTriggerSpec spec = delayed(
        QStringLiteral("TriggeredAttackerLKICopy"),
        QStringLiteral("DB$ Bookkeeping | RememberObjects$ DelayTriggerRememberedLKI | SubAbility$ Sweep"),
        {{QStringLiteral("Sweep"), QStringLiteral("DB$ DestroyAll | ValidCards$ Remembered.Equipment+Attached")}});
    EXPECT_FALSE(raises(spec, QStringLiteral("delayed:RememberObjects.Execute.Bookkeeping")))
        << spec.reasons.join(",").toStdString();
    EXPECT_FALSE(raises(spec, QStringLiteral("delayed:RememberObjects.Execute.DestroyAll")))
        << spec.reasons.join(",").toStdString();
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, DelayedExecuteReflexiveTriggerCarriesTheObjects)
{
    // Goblin Crash Pilot: the sacrificed Vehicle is handed to a reflexive trigger whose chain reads its power.
    const DelayedTriggerSpec spec =
        delayed(QStringLiteral("TriggeredCardLKICopy"),
                QStringLiteral("DB$ ImmediateTrigger | ConditionDefined$ RememberedLKI | ConditionPresent$ Creature | "
                               "RememberObjects$ RememberedLKI | Execute$ Dmg"),
                {{QStringLiteral("Dmg"), QStringLiteral("DB$ DealDamage | ValidTgts$ Any | NumDmg$ X")},
                 {QStringLiteral("X"), QStringLiteral("TriggerRemembered$CardPower")}});
    EXPECT_FALSE(raises(spec, QStringLiteral("delayed:RememberObjects.Execute.ImmediateTrigger")))
        << spec.reasons.join(",").toStdString();
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, DelayedExecuteUncheckedHandlerStillStaysManual)
{
    // The gate is the handler, not the word: a Mill reading the carried set stays manual.
    const DelayedTriggerSpec spec = delayed(QStringLiteral("TriggeredAttackerLKICopy"),
                                            QStringLiteral("DB$ Mill | Defined$ Remembered | NumCards$ 1"));
    EXPECT_TRUE(raises(spec, QStringLiteral("delayed:RememberObjects.Execute.Mill")))
        << spec.reasons.join(",").toStdString();
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, DelayedRememberObjectsExiledCardsWaitsForTheServerGather)
{
    // Tatsumasa, the Dragon's Fang remembers the token that died and the Equipment it exiled. The parser side reads
    // it, but the delayed handler that gathers the parts (delayed_trigger_handler.cpp) is claimed by another slice,
    // so the form stays manual here rather than being accepted with nothing to gather it.
    const DelayedTriggerSpec spec =
        delayed(QStringLiteral("Remembered & ExiledCards"),
                QStringLiteral(
                    "DB$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Defined$ DelayTriggerRememberedLKI"));
    EXPECT_TRUE(raises(spec, QStringLiteral("delayed:RememberObjects.Remembered & ExiledCards")))
        << spec.reasons.join(",").toStdString();
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, DelayedSpawnerFormReadsTheSpawnersAttacker)
{
    // Infinite Authority: the nested delayed trigger remembers the attacker of the trigger that spawned it.
    const DelayedTriggerSpec spec = delayed(QStringLiteral("Spawner>TriggeredAttacker"),
                                            QStringLiteral("DB$ PutCounter | Defined$ DelayTriggerRemembered | "
                                                           "CounterType$ P1P1 | CounterNum$ 1"));
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(",").toStdString();
    EXPECT_EQ(spec.triggeredObject, DelayedTriggerSpec::TriggeredObject::Attacker);
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, ImmediateTriggerOnAnEnteringTriggerCarriesTheEnteringCard)
{
    // Remnant of the Rising Star: "whenever another creature you control enters, you may pay {X}. When you do, put X
    // +1/+1 counters on that creature." The entering permanent is the event card the reflexive chain reads.
    const CardFace face =
        faceOf(QStringLiteral("T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
                              "TriggerZones$ Battlefield | Execute$ TrigImmediateTrig\n"
                              "SVar:TrigImmediateTrig:AB$ ImmediateTrigger | Cost$ X | Execute$ TrigPutCounter | "
                              "RememberObjects$ TriggeredCardLKICopy\n"
                              "SVar:TrigPutCounter:DB$ PutCounter | Defined$ DelayTriggerRememberedLKI | "
                              "CounterType$ P1P1 | CounterNum$ X\n"
                              "SVar:X:Count$xPaid\n"));
    const QStringList reasons = supportReasons(face);
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")))
        << reasons.join(",").toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:PutCounter.Remembered-without-producer")))
        << reasons.join(",").toStdString();
}

TEST(T8332EffectMemoryRememberedAndImprintedRemembP3, ImmediateTriggerOnATriggerWithNoEventCardStaysManual)
{
    // A draw trigger offers no event card: the same link has nothing to carry and stays manual.
    const CardFace face =
        faceOf(QStringLiteral("T:Mode$ Drawn | ValidCard$ Card.YouCtrl | Execute$ TrigImmediateTrig\n"
                              "SVar:TrigImmediateTrig:AB$ ImmediateTrigger | Execute$ TrigPutCounter | "
                              "RememberObjects$ TriggeredCardLKICopy\n"
                              "SVar:TrigPutCounter:DB$ PutCounter | Defined$ DelayTriggerRememberedLKI | "
                              "CounterType$ P1P1 | CounterNum$ 1\n"));
    EXPECT_TRUE(supportReasons(face).contains(QStringLiteral("param:ImmediateTrigger.RememberObjects")));
}
