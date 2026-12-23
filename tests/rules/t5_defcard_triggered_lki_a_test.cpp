// t5a-defcard-triggered-lki-a: the Triggered<Card/Attacker/Blocker/Source/Target>[LKICopy] forms name the
// event's object; the LKICopy spelling is the same object as the plain one (the live card when it is still
// there, its last-known information otherwise), so no API's own live-object reader is required for it.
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

/// A spell line (and its SVar chain), as a made-up card.
QStringList spell(const char *ability, const char *extra = "")
{
    return reasonsOf(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2")
                         .arg(QString::fromLatin1(ability), QString::fromLatin1(extra)));
}
} // namespace

// The LKICopy spelling is the same subject as the plain one, with the flag saying which was written.
TEST(T5DefcardTriggeredLkiA, ParseKeepsTheBaseKind)
{
    const DefinedSpec card = DefinedSpec::parse(QStringLiteral("TriggeredCardLKICopy"));
    EXPECT_EQ(card.kind, DefinedSpec::Triggered);
    EXPECT_TRUE(card.lkiCopy);
    const DefinedSpec plain = DefinedSpec::parse(QStringLiteral("TriggeredCard"));
    EXPECT_EQ(plain.kind, DefinedSpec::Triggered);
    EXPECT_FALSE(plain.lkiCopy);

    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TriggeredAttackerLKICopy")).kind, DefinedSpec::TriggeredAttacker);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TriggeredBlockerLKICopy")).kind, DefinedSpec::TriggeredBlocker);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TriggeredSourceLKICopy")).kind, DefinedSpec::TriggeredSource);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TriggeredTargetLKICopy")).kind, DefinedSpec::TriggeredTarget);
    EXPECT_EQ(DefinedSpec::parse(QStringLiteral("TriggeredNewCardLKICopy")).kind, DefinedSpec::TriggeredNew);

    // A filter after the LKICopy base keeps only matching cards (Aunt May's Spider).
    const DefinedSpec spider = DefinedSpec::parse(QStringLiteral("TriggeredCardLKICopy.Spider"));
    EXPECT_EQ(spider.kind, DefinedSpec::Triggered);
    EXPECT_TRUE(spider.lkiCopy);
    EXPECT_EQ(spider.selector.source, QStringLiteral("Spider"));
    EXPECT_TRUE(spider.selectorErrors.isEmpty());
}

// The LKI spelling reads the offer's record, so no per-API allow list applies to either spelling (LKI-TRIGGERED:
// the plain and the LKICopy form name the same object).
TEST(T5DefcardTriggeredLkiA, ReasonsDoNotRestrictTheLkiCopySpelling)
{
    EXPECT_TRUE(
        DefinedSpec::parse(QStringLiteral("TriggeredBlockerLKICopy")).reasons(QStringLiteral("Tap"), false).isEmpty());
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("TriggeredBlocker")).reasons(QStringLiteral("Tap"), false).isEmpty());
    EXPECT_TRUE(DefinedSpec::parse(QStringLiteral("TriggeredSourceLKICopy"))
                    .reasons(QStringLiteral("ChangeZone"), false)
                    .isEmpty());
    EXPECT_TRUE(
        DefinedSpec::parse(QStringLiteral("TriggeredSource")).reasons(QStringLiteral("ChangeZone"), false).isEmpty());
}

// The spell's card for a spell-cast trigger: exiling it from the stack reads the triggering spell.
TEST(T5DefcardTriggeredLkiA, ChangeZoneTriggeredCardOnSpellCast)
{
    const QStringList reasons =
        triggered("SpellCast | ValidCard$ Card | Execute$ Trig",
                  "ChangeZone | Defined$ TriggeredCardLKICopy | Origin$ Stack | Destination$ Exile");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QStringLiteral("; ")).toStdString();
}

// Attacking/blocking creatures are the event's objects: Pump, counters and damage read the LKICopy spelling.
TEST(T5DefcardTriggeredLkiA, CombatObjectsReadable)
{
    const auto expectReadable = [](const QStringList &reasons, const char *label) {
        EXPECT_TRUE(reasons.isEmpty()) << label << ": " << reasons.join(QStringLiteral("; ")).toStdString();
    };
    expectReadable(triggered("Attacks | ValidCard$ Creature | Execute$ Trig",
                             "Pump | Defined$ TriggeredAttackerLKICopy | NumAtt$ +1"),
                   "Pump attacker");
    expectReadable(
        triggered("AttackerBlockedByCreature | ValidCard$ Creature | ValidBlocker$ Creature | Execute$ Trig",
                  "ChangeZone | Defined$ TriggeredBlockerLKICopy | Origin$ Battlefield | Destination$ Library"),
        "ChangeZone blocker");
    expectReadable(triggeredWith("DamageDone", "ValidSource$ Creature",
                                 "DealDamage | Defined$ TriggeredSourceLKICopy | NumDmg$ 1"),
                   "DealDamage source");
    expectReadable(triggeredWith("DamageDone", "ValidTarget$ Creature",
                                 "GainControl | Defined$ TriggeredTargetLKICopy | NewController$ You"),
                   "GainControl target");
}

// One script per shape of this slice: each must be supportable on the trigger that supplies its object.
TEST(T5DefcardTriggeredLkiA, EveryTriggeredLkiShape)
{
    struct Case
    {
        const char *label;
        QStringList reasons;
    };
    const QList<Case> cases = {
        {"animate attacker", triggered("Attacks | ValidCard$ Creature | Execute$ Trig",
                                       "Animate | Defined$ TriggeredAttackerLKICopy | Colors$ Green")},
        {"animate blocker", triggered("Blocks | ValidCard$ Creature | Execute$ Trig",
                                      "Animate | Defined$ TriggeredBlockerLKICopy | Types$ Bird")},
        {"animate target",
         triggeredWith("DamageDone", "ValidSource$ Card.Self | ValidTarget$ Creature",
                       "Animate | Defined$ TriggeredTargetLKICopy | ConditionDefined$ TriggeredTargetLKICopy | "
                       "ConditionPresent$ Card.inZoneBattlefield")},
        {"pump blocker", triggered("Blocks | ValidCard$ Creature | Execute$ Trig",
                                   "Pump | Defined$ TriggeredBlockerLKICopy | NumDef$ +1")},
        {"tap blocker",
         triggered("Blocks | ValidCard$ Creature | Execute$ Trig", "Tap | Defined$ TriggeredBlockerLKICopy")},
        {"remove counter blocker",
         triggered("Blocks | ValidCard$ Creature | Execute$ Trig",
                   "RemoveCounter | Defined$ TriggeredBlockerLKICopy | CounterType$ ICE | CounterNum$ 1")},
        {"deal damage blocker", triggered("Blocks | ValidCard$ Creature | Execute$ Trig",
                                          "DealDamage | Defined$ TriggeredBlockerLKICopy | NumDmg$ 2")},
        {"attach blocker",
         triggered("Blocks | ValidCard$ Creature | Execute$ Trig",
                   "Attach | ValidTgts$ Equipment.YouCtrl | Object$ Targeted | Defined$ TriggeredBlockerLKICopy")},
        {"multiply source", triggeredWith("DamageDone", "ValidSource$ Creature",
                                          "MultiplyCounter | Defined$ TriggeredSourceLKICopy | CounterType$ P1P1")},
        {"connive attacker",
         triggered("Attacks | ValidCard$ Creature | Execute$ Trig", "Connive | Defined$ TriggeredAttackerLKICopy")},
        {"connive source", triggeredWith("DamageDone", "ValidSource$ Creature",
                                         "Connive | Defined$ TriggeredSourceLKICopy | ConniveNum$ 1")},
        {"condition attacker", triggered("Attacks | ValidCard$ Creature | Execute$ Trig",
                                         "Sacrifice | ConditionDefined$ TriggeredAttackerLKICopy | "
                                         "ConditionPresent$ Card.counters_GE3_P1P1")},
        {"condition source", triggeredWith("DamageDone", "ValidSource$ Creature",
                                           "Draw | ConditionDefined$ TriggeredSourceLKICopy | "
                                           "ConditionPresent$ Creature.counters_GE1_P1P1")},
        {"condition new card",
         triggered("ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | Execute$ Trig",
                   "ChangeZone | Origin$ Exile | Destination$ Graveyard | Defined$ Imprinted | "
                   "ConditionDefined$ TriggeredNewCardLKICopy | ConditionPresent$ Card | ConditionCompare$ EQ1")},
        {"pump new card",
         triggered("ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ Trig",
                   "Pump | Defined$ TriggeredNewCardLKICopy | PumpZone$ Graveyard | NumAtt$ -1")},
        // t8-208: the host of the trigger card, from the record its leaving kept.
        {"destroy attached-by card",
         triggeredWith("ChangesZone", "Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self",
                       "Destroy | Defined$ AttachedBy TriggeredCardLKICopy")},
    };
    for (const Case &each : cases) {
        EXPECT_TRUE(each.reasons.isEmpty())
            << each.label << ": " << each.reasons.join(QStringLiteral("; ")).toStdString();
    }
}

// The trigger's event must supply the object: the same link on a trigger with no attacker/source stays manual.
TEST(T5DefcardTriggeredLkiA, TriggerScopeGate)
{
    EXPECT_FALSE(triggered("AttackerBlockedByCreature | ValidCard$ Creature | ValidBlocker$ Creature | Execute$ Trig",
                           "ChangeZone | Defined$ TriggeredSourceLKICopy | Origin$ Battlefield | Destination$ Hand")
                     .isEmpty());
    EXPECT_FALSE(triggered("DamageDone | ValidSource$ Creature | Execute$ Trig",
                           "Pump | Defined$ TriggeredAttackerLKICopy | NumAtt$ 1")
                     .isEmpty());
}

// Forms of this slice that still need another seam (spawner objects of the LKI card): pinned here so a later change
// makes them deliberate.
TEST(T5DefcardTriggeredLkiA, StillManualForms)
{
    const auto manual = [](const QStringList &reasons, const char *label) { EXPECT_FALSE(reasons.isEmpty()) << label; };
    manual(triggered("Attacks | ValidCard$ Creature | Execute$ Trig",
                     "ChangeZone | Defined$ Self & Spawner>TriggeredAttackerLKICopy | Origin$ Battlefield | "
                     "Destination$ Hand"),
           "no trigger made this one, so there is no spawner to read");
    // #2189 read TriggeredObject[LKICopy] as the event card, which a counter event records (the permanent the
    // counters went on); an object the counter event has no record of stays manual.
    EXPECT_TRUE(triggeredWith("CounterPlayerAddedAll", "ValidObject$ Creature | ValidSource$ You",
                              "Tap | Defined$ TriggeredObjectLKICopy")
                    .isEmpty());
    manual(triggeredWith("CounterPlayerAddedAll", "ValidObject$ Creature | ValidSource$ You",
                         "Tap | Defined$ TriggeredAttackerLKICopy"),
           "a counter event records no attacker");
}
