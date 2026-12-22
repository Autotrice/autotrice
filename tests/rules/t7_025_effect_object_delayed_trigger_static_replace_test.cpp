/** @file t7_025_effect_object_delayed_trigger_static_replace_test.cpp
 *  @brief T7-025: an Effect object (delayed trigger, static, replacement) that names `Remembered` reads the set its
 *         creating chain carried, even when the creating link itself does not remember. Made-up SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/memory_spec.h>

using namespace rules;

namespace
{

CardFace faceOf(const char *body)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\n") + QString::fromLatin1(body);
    return CardScript::parse(text).faces[0];
}

MemoryUse useOf(const char *body)
{
    return memoryUseOf(faceOf(body));
}

EffectStaticSpec parse(const QString &link, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars);
}

QStringList reasonsOf(const EffectStaticSpec &spec)
{
    return spec.reasons;
}

} // namespace

// ---- memory_spec: the Effect / DelayedTrigger link starts a new object ----

TEST(T7_025_EffectObjectMemory, DelayedTriggerReadingTheCarriedSetPersists)
{
    // A link remembers, then hands the set to a delayed trigger whose Execute chain reads it: the delayed trigger
    // is a new object, so this is a read of the stored memory, not a read inside one chain.
    EXPECT_TRUE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBDelay\n"
                      "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ TrigRead\n"
                      "SVar:TrigRead:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                    .persistsRemembered);
}

TEST(T7_025_EffectObjectMemory, EffectStaticReadingTheCarriedSetPersists)
{
    EXPECT_TRUE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBEffect\n"
                      "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPump\n"
                      "SVar:STPump:Mode$ Continuous | Affected$ Creature.IsRemembered | AddPower$ 1\n")
                    .persistsRemembered);
}

TEST(T7_025_EffectObjectMemory, EffectReplacementReadingTheCarriedSetPersists)
{
    EXPECT_TRUE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBEffect\n"
                      "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrev\n"
                      "SVar:RPrev:Event$ DamageDone | ActiveZones$ Command | ValidTarget$ Card.IsRemembered | "
                      "Prevent$ True\n")
                    .persistsRemembered);
}

TEST(T7_025_EffectObjectMemory, DelayedTriggerKeepingItsOwnSetDoesNotNeedTheCarriedOne)
{
    // The delayed trigger remembers its own target before the read: the read is served by that set.
    EXPECT_FALSE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBDelay\n"
                       "SVar:DBDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | RememberObjects$ Targeted | "
                       "Execute$ TrigRead\n"
                       "SVar:TrigRead:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                     .persistsRemembered);
}

TEST(T7_025_EffectObjectMemory, DelayedTriggerWithNoEarlierProducerDoesNotPersist)
{
    EXPECT_FALSE(useOf("A:AB$ DelayedTrigger | Mode$ Phase | Phase$ Upkeep | Execute$ TrigRead\n"
                       "SVar:TrigRead:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                     .persistsRemembered);
}

TEST(T7_025_EffectObjectMemory, ReadBeforeTheObjectBoundaryStaysOneChain)
{
    // No Effect / DelayedTrigger link between the writer and the reader: the same resolve serves the read.
    EXPECT_FALSE(useOf("A:AB$ Destroy | Cost$ T | ValidTgts$ Creature | RememberTargets$ True | SubAbility$ DBRead\n"
                       "SVar:DBRead:DB$ Draw | Defined$ Remembered | NumCards$ 1\n")
                     .persistsRemembered);
}

// ---- effect_static: the Effect's own lines may judge the set it keeps ----

TEST(T7_025_EffectObjectMemory, BlockedAttackerTriggerReadsTheRememberedCard)
{
    // The effect remembers itself; its trigger judges the attacker that got blocked (the event subject).
    const QMap<QString, QString> svars{
        {"TrigBlocked", "Mode$ AttackerBlockedByCreature | ValidCard$ Creature.IsRemembered | ValidBlocker$ "
                        "Creature.ChosenColor | Execute$ ABDestroy"},
        {"ABDestroy", "DB$ Destroy | Defined$ TriggeredBlockerLKICopy"}};
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ Self | Triggers$ TrigBlocked", svars);
    EXPECT_TRUE(spec.supported()) << reasonsOf(spec).join(",").toStdString();
}

TEST(T7_025_EffectObjectMemory, ControllerChangeTriggerReadsTheRememberedCard)
{
    // The effect remembers the parent's target; its trigger judges the permanent whose controller changed.
    const QMap<QString, QString> svars{
        {"TrigChangeController",
         "Mode$ ChangesController | ValidCard$ Card.IsRemembered | ValidOriginalController$ You | TriggerZones$ "
         "Command | Execute$ TrigUnattach"},
        {"TrigUnattach", "DB$ Unattach | Defined$ Remembered"}};
    const EffectStaticSpec spec = parse(
        "DB$ Effect | RememberObjects$ ParentTarget | Duration$ Permanent | Triggers$ TrigChangeController", svars);
    EXPECT_TRUE(spec.supported()) << reasonsOf(spec).join(",").toStdString();
}

TEST(T7_025_EffectObjectMemory, ExcludingTheRememberedSourceDoesNotWatchItLeaving)
{
    // "another creature dies": the remembered source is left OUT of the watched set, so the effect does not end when
    // it leaves and its set is not pruned by the move.
    const QMap<QString, QString> svars{
        {"DieTrigger",
         "Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.!IsRemembered | "
         "Execute$ TrigPump"},
        {"TrigPump", "DB$ PumpAll | ValidCards$ Creature | NumAtt$ 1"}};
    const EffectStaticSpec spec = parse("DB$ Effect | RememberObjects$ Self | Triggers$ DieTrigger", svars);
    EXPECT_TRUE(spec.supported()) << reasonsOf(spec).join(",").toStdString();
    EXPECT_FALSE(spec.watchesLeaving);
}

TEST(T7_025_EffectObjectMemory, StaticReadingASetNoChainMakesStaysManual)
{
    // Nothing on the face remembers: the static has no set to read, so it stays manual.
    const QMap<QString, QString> svars{{"STPump", "Mode$ Continuous | Affected$ Creature.IsRemembered | AddPower$ 1"}};
    const EffectStaticSpec spec = parse("DB$ Effect | StaticAbilities$ STPump", svars);
    EXPECT_FALSE(spec.supported());
    EXPECT_TRUE(reasonsOf(spec).contains(QStringLiteral("static:remembered")))
        << reasonsOf(spec).join(",").toStdString();
}
