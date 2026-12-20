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
                          "Pump | Defined$ TriggeredCard | PumpZone$ Graveyard | KW$ Unearth:5 | Duration$ Perpetual"),
                "Pump on a dies trigger");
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

// The spawner's objects are not carried by a delayed trigger's offer record yet: pinned so a later change is
// deliberate (see the PR's Still manual list).
TEST(T5DefcardTriggeredLkiB, SpawnerTriggeredCardStaysManual)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
                                 "T:Mode$ Sacrificed | ValidPlayer$ You | ValidCard$ Desert.YouCtrl | "
                                 "Execute$ TrigDelay | TriggerZones$ Battlefield\n"
                                 "SVar:TrigDelay:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                                 "Execute$ TrigReturn\n"
                                 "SVar:TrigReturn:DB$ ChangeZone | Defined$ Spawner>TriggeredCard | "
                                 "Origin$ Graveyard | Destination$ Battlefield\n"));
    EXPECT_EQ(reasons, QStringList{QStringLiteral("T:0:defined:ChangeZone.Spawner>TriggeredCard")});
}
