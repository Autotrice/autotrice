// t5a-defcard-triggered-lki-b: the plain (non-LKICopy) Triggered* Defined forms and the plural spellings
// (TriggeredAttackers / TriggeredBlockers / TriggeredSources / TriggeredTargets / TriggeredSpellAbilityTargets)
// name the trigger's objects for every reader, not only the APIs on an allow list: each form is gated by the
// event that fills its record field instead.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : s.abilities) {
        for (const QString &reason : ability.reasons) {
            reasons.append(ability.source + QLatin1Char(':') + reason);
        }
        for (const QString &reason : ability.manualReasons) {
            reasons.append(ability.source + QLatin1Char(':') + reason);
        }
    }
    for (const QString &reason : s.vetoReasons) {
        reasons.append(QStringLiteral("veto:") + reason);
    }
    return reasons;
}

/// A creature with one trigger line whose Execute$ runs @p execute (a DB$ line, registered as SVar:Trig).
QStringList triggered(const char *trigger, const char *execute)
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\nT:Mode$ %1 | "
                                    "ValidCard$ Creature | Execute$ Trig | TriggerZones$ Battlefield\n"
                                    "SVar:Trig:DB$ %2\n")
                         .arg(QString::fromLatin1(trigger), QString::fromLatin1(execute)));
}

/// Like triggered(), with extra trigger parameters (ValidSource$, ValidTarget$, Origin$...) and extra SVars.
QStringList triggeredWith(const char *trigger, const char *triggerParams, const char *execute)
{
    return reasonsOf(
        QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\nT:Mode$ %1 | %2 | "
                       "Execute$ Trig | TriggerZones$ Battlefield\n"
                       "SVar:Trig:DB$ %3\n")
            .arg(QString::fromLatin1(trigger), QString::fromLatin1(triggerParams), QString::fromLatin1(execute)));
}

void expectClean(const QStringList &reasons, const char *label)
{
    EXPECT_TRUE(reasons.isEmpty()) << label << ": " << reasons.join(QStringLiteral("; ")).toStdString();
}
} // namespace

// The plural spelling parses as its base kind with the flag set, for every Triggered* base.
TEST(T5DefcardTriggeredLkiB, ParseKeepsTheBaseKindAndSetsPlural)
{
    const QList<QPair<QString, DefinedSpec::Kind>> forms = {
        {QStringLiteral("TriggeredAttackers"), DefinedSpec::TriggeredAttacker},
        {QStringLiteral("TriggeredBlockers"), DefinedSpec::TriggeredBlocker},
        {QStringLiteral("TriggeredSources"), DefinedSpec::TriggeredSource},
        {QStringLiteral("TriggeredTargets"), DefinedSpec::TriggeredTarget},
        {QStringLiteral("TriggeredSpellAbilityTargets"), DefinedSpec::TriggeredSpellAbilityTargets},
    };
    for (const auto &[form, kind] : forms) {
        const DefinedSpec spec = DefinedSpec::parse(form);
        EXPECT_EQ(spec.kind, kind) << form.toStdString();
        EXPECT_TRUE(spec.plural || form == QStringLiteral("TriggeredSpellAbilityTargets")) << form.toStdString();
    }
    // The singular spellings stay singular.
    EXPECT_FALSE(DefinedSpec::parse(QStringLiteral("TriggeredCard")).plural);
    // A filter after the plural base is kept (the LKICopy spelling too).
    const DefinedSpec filtered = DefinedSpec::parse(QStringLiteral("TriggeredBlockersLKICopy.Spider"));
    EXPECT_EQ(filtered.kind, DefinedSpec::TriggeredBlocker);
    EXPECT_TRUE(filtered.plural);
    EXPECT_TRUE(filtered.lkiCopy);
    EXPECT_EQ(filtered.selector.source, QStringLiteral("Spider"));
}

// A leave trigger names the card in its new zone: the record keeps it with its last-known facts, so the plain
// spelling reads it like the LKICopy one (defined_resolver reads the record's new card).
TEST(T5DefcardTriggeredLkiB, ADyingCardsCardIsReadable)
{
    expectClean(triggered("ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                          "PutCounter | Defined$ TriggeredCard | CounterType$ P1P1 | CounterNum$ 1"),
                "PutCounter on a dies trigger");
    expectClean(triggered("ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                          "Pump | Defined$ TriggeredCard | PumpZone$ Graveyard | KW$ Haste | Duration$ Perpetual"),
                "Pump on a dies trigger");
    // PUMP-KW-MANUAL: a perpetual Unearth grant is outside the end-of-turn graveyard cast permission the server
    // records, so the support check reports the manual family instead of silently doing nothing (#4248). The
    // trigger itself still runs.
    const QStringList unearth =
        triggered("ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                  "Pump | Defined$ TriggeredCard | PumpZone$ Graveyard | KW$ Unearth:5 | Duration$ Perpetual");
    EXPECT_TRUE(unearth.contains(QStringLiteral("T:0:pump-kw-manual:Unearth"))) << unearth.join("; ").toStdString();
}

// The spell-cast trigger's card is the spell on the stack, and every Triggered* form it supplies is readable.
TEST(T5DefcardTriggeredLkiB, SpellCastSuppliesTheStackCardAndItsTargets)
{
    expectClean(triggered("SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You",
                          "Pump | Defined$ TriggeredCard | PumpZone$ Stack | KW$ Haste"),
                "Pump on the stack card");
    expectClean(triggeredWith("SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
                              "Pump | Defined$ TriggeredSpellAbilityTargets | KW$ Flying"),
                "Pump on the spell's targets");
    expectClean(triggeredWith("SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
                              "Pump | Defined$ TriggeredSpellAbilityTargets | KW$ Flying | ConditionPlayerTurn$ True"),
                "the same with a condition");
}

// Each plural spelling is supplied by the event that keeps its list.
TEST(T5DefcardTriggeredLkiB, PluralSpellingsReadTheEventsList)
{
    expectClean(triggeredWith("AttackersDeclared", "ValidAttackers$ Creature.YouCtrl | AttackingPlayer$ You",
                              "Pump | Defined$ TriggeredAttackers | NumAtt$ +1"),
                "TriggeredAttackers of a declaration");
    expectClean(triggeredWith("DamageDoneOnce", "ValidSource$ Creature.YouCtrl | ValidTarget$ Player",
                              "PutCounter | Defined$ TriggeredSources | CounterType$ P1P1 | CounterNum$ 1"),
                "TriggeredSources of a damage batch");
    expectClean(triggeredWith("DamageDoneOnce", "ValidSource$ Creature.YouCtrl | ValidTarget$ Player",
                              "Tap | Defined$ TriggeredSources"),
                "TriggeredSources with another API");
    expectClean(triggered("AttackerBlocked | ValidCard$ Card.Self | ValidBlocker$ Creature",
                          "DealDamage | Defined$ TriggeredBlockers | NumDmg$ 2"),
                "TriggeredBlockers of a blocked attacker");
    expectClean(triggeredWith("DamageAll", "ValidSource$ Card.Self | ValidTarget$ Player",
                              "Dig | Defined$ TriggeredTargets | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile"),
                "TriggeredTargets of a damage-all trigger");
}

// The singular spellings read the same record for APIs that used to be outside an allow list.
TEST(T5DefcardTriggeredLkiB, OtherApisReadTheSingularForms)
{
    expectClean(triggered("AttackerBlockedByCreature | ValidCard$ Card.Self | ValidBlocker$ Creature",
                          "Tap | Defined$ TriggeredBlocker"),
                "Tap on the blocker");
    expectClean(triggeredWith("DamageDone", "ValidSource$ Creature | ValidTarget$ Creature",
                              "PutCounter | Defined$ TriggeredSource | CounterType$ P1P1 | CounterNum$ 1"),
                "PutCounter on the damage source");
    expectClean(triggeredWith("DamageDone", "ValidSource$ Card.Self | ValidTarget$ Creature",
                              "GainControl | Defined$ TriggeredTargetLKICopy | NewController$ You"),
                "GainControl of the damaged card");
    expectClean(triggeredWith("ChangesZone", "Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl",
                              "PutCounter | Defined$ TriggeredCardLKICopy.Spider | CounterType$ P1P1 | CounterNum$ 1"),
                "a filtered LKICopy form");
}

// A discarded batch is a batch too: a DelayedTrigger can read it as TriggeredCards.
TEST(T5DefcardTriggeredLkiB, DiscardedAllSuppliesTriggeredCards)
{
    expectClean(reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                                         "T:Mode$ DiscardedAll | ValidCard$ Card.YouCtrl | Execute$ Trig | "
                                         "TriggerZones$ Battlefield\n"
                                         "SVar:Trig:DB$ ChangeZone | Defined$ TriggeredCards | Origin$ Graveyard | "
                                         "Destination$ Hand\n")),
                "ChangeZone of the discarded cards");
}

namespace
{
/// A creature with one trigger line (with @p triggerParams, if any) whose Execute$ runs @p execute.
QStringList scripted(const char *trigger, const char *triggerParams, const char *execute)
{
    const QString params = QString::fromLatin1(triggerParams);
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                                    "T:Mode$ %1 | %2Execute$ Trig | TriggerZones$ Battlefield\n"
                                    "SVar:Trig:DB$ %3\n")
                         .arg(QString::fromLatin1(trigger))
                         .arg(params.isEmpty() ? QString() : params + QStringLiteral(" | "))
                         .arg(QString::fromLatin1(execute)));
}

/// Whether @p reasons holds @p reason exactly (reasonsOf prefixes each with its source, `T:0:`).
bool hasReason(const QStringList &reasons, const QString &reason)
{
    for (const QString &each : reasons) {
        if (each == reason || each.endsWith(QLatin1Char(':') + reason)) {
            return true;
        }
    }
    return false;
}
} // namespace

// Every blocking reason of the slice, one made-up script each, in the trigger context that fills the record
// field the form reads: the form must no longer be refused. The pairs are the coverage report's list.
TEST(T5DefcardTriggeredLkiB, EveryListedReasonIsCleared)
{
    struct Case
    {
        const char *label;
        const char *trigger;
        const char *params;
        const char *execute;
        const char *reason;
    };
    const Case cases[] = {
        {"Pump.TriggeredCard", "ChangesZone", "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
         "Pump | Defined$ TriggeredCard | PumpZone$ Graveyard | NumAtt$ +1", "defined:Pump.TriggeredCard"},
        {"Pump.TriggeredAttackers", "AttackersDeclared", "ValidAttackers$ Creature.YouCtrl | AttackingPlayer$ You",
         "Pump | Defined$ TriggeredAttackers | NumAtt$ +1", "defined:Pump.TriggeredAttackers"},
        {"PutCounter.TriggeredSources", "DamageDone", "ValidSource$ Creature.YouCtrl | ValidTarget$ Player",
         "PutCounter | Defined$ TriggeredSources | CounterType$ P1P1 | CounterNum$ 1",
         "defined:PutCounter.TriggeredSources"},
        {"PutCounter.TriggeredTarget", "DamageDone", "ValidSource$ Card.Self | ValidTarget$ Creature",
         "PutCounter | Defined$ TriggeredTarget | CounterType$ P1P1 | CounterNum$ 1",
         "defined:PutCounter.TriggeredTarget"},
        {"Animate.TriggeredCard", "ChangesZone", "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
         "Animate | Defined$ TriggeredCard | Colors$ Green", "defined:Animate.TriggeredCard"},
        {"Pump.TriggeredSpellAbilityTargets", "SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
         "Pump | Defined$ TriggeredSpellAbilityTargets | KW$ Flying", "defined:Pump.TriggeredSpellAbilityTargets"},
        {"PutCounter.TriggeredAttackers", "AttackersDeclared",
         "ValidAttackers$ Creature.YouCtrl | AttackingPlayer$ You",
         "PutCounter | Defined$ TriggeredAttackers | CounterType$ P1P1 | CounterNum$ 1",
         "defined:PutCounter.TriggeredAttackers"},
        {"ChangeZone.TriggeredCards", "DiscardedAll", "ValidCard$ Card.YouCtrl",
         "ChangeZone | Defined$ TriggeredCards | Origin$ Graveyard | Destination$ Hand",
         "defined:ChangeZone.TriggeredCards"},
        {"DealDamage.TriggeredAttackers", "AttackersDeclared",
         "ValidAttackers$ Creature.YouCtrl | AttackingPlayer$ You",
         "DealDamage | Defined$ TriggeredAttackers | NumDmg$ 1", "defined:DealDamage.TriggeredAttackers"},
        {"DealDamage.TriggeredBlockers", "AttackerBlocked", "ValidCard$ Card.Self | ValidBlocker$ Creature",
         "DealDamage | Defined$ TriggeredBlockers | NumDmg$ 1", "defined:DealDamage.TriggeredBlockers"},
        {"Dig.TriggeredTargets", "DamageAll", "ValidSource$ Card.Self | ValidTarget$ Player",
         "Dig | Defined$ TriggeredTargets | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile",
         "defined:Dig.TriggeredTargets"},
        {"NameCard.TriggeredTarget", "DamageDone", "ValidSource$ Card.Self | ValidTarget$ Creature",
         "NameCard | Defined$ TriggeredTarget", "defined:NameCard.TriggeredTarget"},
        {"Play.TriggeredCard", "ChangesZone", "Origin$ Any | Destination$ Exile | ValidCard$ Card.YouOwn",
         "Play | Defined$ TriggeredCard", "defined:Play.TriggeredCard"},
        {"Pump.TriggeredCard & Remembered", "ChangesZone",
         "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
         "ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
         "SubAbility$ Trig2\nSVar:Trig2:DB$ Pump | Defined$ TriggeredCard & Remembered | NumAtt$ +1",
         "defined:Pump.TriggeredCard & Remembered"},
        {"PutCounter.TriggeredCard", "ChangesZone",
         "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
         "PutCounter | Defined$ TriggeredCard | CounterType$ P1P1 | CounterNum$ 1", "defined:PutCounter.TriggeredCard"},
        {"Tap.TriggeredSources", "DamageDone", "ValidSource$ Creature.YouCtrl | ValidTarget$ Player",
         "Tap | Defined$ TriggeredSources", "defined:Tap.TriggeredSources"},
        {"Untap.TriggeredSpellAbilityTargets", "SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
         "Untap | Defined$ TriggeredSpellAbilityTargets", "defined:Untap.TriggeredSpellAbilityTargets"},
        {"Pump.TriggeredBlocker", "AttackerBlockedByCreature", "ValidCard$ Card.Self | ValidBlocker$ Creature",
         "Pump | Defined$ TriggeredBlocker | NumAtt$ +1", "defined:Pump.TriggeredBlocker"},
        {"PutCounter.TriggeredSource", "DamageDone", "ValidSource$ Creature | ValidTarget$ Player",
         "PutCounter | Defined$ TriggeredSource | CounterType$ P1P1 | CounterNum$ 1",
         "defined:PutCounter.TriggeredSource"},
    };
    for (const Case &each : cases) {
        const QStringList reasons = scripted(each.trigger, each.params, each.execute);
        EXPECT_FALSE(hasReason(reasons, QString::fromLatin1(each.reason)))
            << each.label << ": " << reasons.join(QStringLiteral("; ")).toStdString();
    }
}

// The spell's targets as a ConditionDefined$ subject: the offer's spell supplies them too.
TEST(T5DefcardTriggeredLkiB, ConditionDefinedReadsTheSpellTargets)
{
    const QStringList reasons =
        scripted("SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
                 "Pump | Defined$ Self | ConditionDefined$ TriggeredSpellAbilityTargets | ConditionPresent$ Creature");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("defined:TriggeredSpellAbilityTargets")))
        << reasons.join(QStringLiteral("; ")).toStdString();
}

// #2414 reads GainControl of the triggering spell's targets (Dack Fayden's emblem) through the shared Defined reader
// when the link takes no target of its own; a trigger whose event has no spell, or a link with its own target, stays
// manual.
TEST(T5DefcardTriggeredLkiB, GainControlReadsTheTriggeringSpellsTargets)
{
    const QStringList reasons = scripted("SpellCast", "ValidActivatingPlayer$ You | TargetsValid$ Creature",
                                         "GainControl | Defined$ TriggeredSpellAbilityTargets | NewController$ You");
    EXPECT_FALSE(hasReason(reasons, QStringLiteral("defined:TriggeredSpellAbilityTargets")))
        << reasons.join(QStringLiteral("; ")).toStdString();
    const QStringList noSpell =
        scripted("ChangesZone", "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature",
                 "GainControl | Defined$ TriggeredSpellAbilityTargets | NewController$ You");
    EXPECT_TRUE(hasReason(noSpell, QStringLiteral("defined:GainControl.TriggeredSpellAbilityTargets")))
        << noSpell.join(QStringLiteral("; ")).toStdString();
}

// A delayed trigger's offer keeps the record of the trigger that made it, so its chain reads that trigger's card
// (Desert Warfare). Without a delayed trigger in between there is no such record.
TEST(T5DefcardTriggeredLkiB, SpawnerTriggeredCardIsReadByADelayedTriggerOnly)
{
    const auto returning = [](const QString &execute, const QString &subject) {
        return reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                                        "T:Mode$ Sacrificed | ValidPlayer$ You | ValidCard$ Desert.YouCtrl | "
                                        "Execute$ %1 | TriggerZones$ Battlefield\n"
                                        "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                        "Execute$ TrigReturn\n"
                                        "SVar:TrigReturn:DB$ ChangeZone | Defined$ %2 | "
                                        "Origin$ Graveyard | Destination$ Battlefield\n")
                             .arg(execute, subject));
    };
    const QStringList delayed = returning(QStringLiteral("TrigDelay"), QStringLiteral("Spawner>TriggeredCard"));
    EXPECT_TRUE(delayed.isEmpty()) << delayed.join(QStringLiteral("; ")).toStdString();
    EXPECT_EQ(returning(QStringLiteral("TrigReturn"), QStringLiteral("Spawner>TriggeredCard")),
              QStringList{QStringLiteral("T:0:defined:ChangeZone.Spawner>TriggeredCard")});
    // Only the event is kept, not what the making trigger's cost sacrificed.
    EXPECT_FALSE(returning(QStringLiteral("TrigDelay"), QStringLiteral("Spawner>Sacrificed")).isEmpty());
}
