// T8-222 (part 4 of 7): condition gates that read what an earlier link of the same chain changed, for the
// `condition:after-<api>` refusals of PutCounter/RemoveCounter, MakeCard, NameCard and PeekAndReveal.
//
// The gate is measured when the link is planned, before the earlier links have run, so it stands only when nothing
// earlier writes a fact it reads. The fixtures below are the in-scope cards' scripts, trimmed to the links that carry
// the gate. Kept verbatim otherwise.

#include <QMap>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// The support reasons of every ability of every face of @p script.
QStringList reasonsFor(const QString &script)
{
    QStringList reasons;
    for (const CardFace &face : CardScript::parse(script).faces) {
        for (const auto &ability : checkSupport(face).abilities) {
            reasons += ability.reasons;
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

/// True when @p reasons names @p reason (the coverage dump joins reasons with commas).
bool has(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}

/// The card script of @p name, trimmed to the links that carry the gate.
QString card(const char *name)
{
    static const QMap<QString, QString> cards = {
        // PutCounter then a Sacrifice gated on the counters it just put: the two links are the same resolve.
        {QStringLiteral("Charitable Levy"),
         QStringLiteral("Name:Charitable Levy\nManaCost:1 W\nTypes:Enchantment\n"
                        "T:Mode$ SpellCast | ValidCard$ Card.nonCreature | ValidActivatingPlayer$ Player | "
                        "Execute$ TrigPutCounter | TriggerZones$ Battlefield\n"
                        "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ COLLECTION | "
                        "CounterNum$ 1 | SubAbility$ DBSac\n"
                        "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | "
                        "ConditionPresent$ Card.Self+counters_GE3_COLLECTION | RememberSacrificed$ True | "
                        "SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | ConditionDefined$ Remembered | ConditionPresent$ Card | "
                        "SubAbility$ DBChangeZone\n"
                        "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Library | ConditionDefined$ Remembered | "
                        "ConditionPresent$ Card | Destination$ Battlefield | ChangeType$ Plains | Tapped$ True | "
                        "ChangeNum$ 1 | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        {QStringLiteral("Daredevil Dragster"),
         QStringLiteral("Name:Daredevil Dragster\nManaCost:3\nTypes:Artifact Vehicle\nPT:4/4\n"
                        "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ Player | Execute$ TrigPutCounter | "
                        "TriggerZones$ Battlefield\n"
                        "SVar:TrigPutCounter:DB$ PutCounter | CounterType$ VELOCITY | CounterNum$ 1 | "
                        "SubAbility$ DBSac\n"
                        "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | RememberSacrificed$ True | "
                        "ConditionPresent$ Card.Self+counters_GE2_VELOCITY | SubAbility$ DBDraw\n"
                        "SVar:DBDraw:DB$ Draw | NumCards$ 2 | ConditionDefined$ Remembered | "
                        "ConditionPresent$ Card | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        // The same guarded sacrifice, followed by a "when you do" trigger (Lavabrink Floodgates' shape).
        {QStringLiteral("Test Floodgates"),
         QStringLiteral("Name:Test Floodgates\nManaCost:3 R\nTypes:Artifact\n"
                        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigPutCounter | "
                        "TriggerZones$ Battlefield\n"
                        "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ DOOM | CounterNum$ 1 | "
                        "SubAbility$ DBSac\n"
                        "SVar:DBSac:DB$ Sacrifice | SacValid$ Self | "
                        "ConditionPresent$ Card.Self+counters_GE3_DOOM | RememberSacrificed$ True | "
                        "SubAbility$ DBTrigger\n"
                        "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ TrigDamage | ConditionDefined$ Remembered | "
                        "ConditionPresent$ Card | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:TrigDamage:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 6\n")},
        // MakeCard remembers the conjured card, then the combat link reads it: it exists only once the plan runs.
        {QStringLiteral("Kari Zev, Crew of Two"),
         QStringLiteral("Name:Kari Zev, Crew of Two\nManaCost:2 R R\nTypes:Legendary Creature Human Pirate\n"
                        "PT:3/3\nK:Menace\nK:Haste\n"
                        "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigConjure | TriggerZones$ Battlefield\n"
                        "SVar:TrigConjure:DB$ MakeCard | Conjure$ True | Name$ Ragavan, Nimble Pilferer | "
                        "Zone$ Battlefield | Tapped$ True | RememberMade$ True | SubAbility$ DBSetAttacking\n"
                        "SVar:DBSetAttacking:DB$ ChangeCombatants | Defined$ Remembered | "
                        "ConditionDefined$ Remembered | ConditionPresent$ Card.YouCtrl | Attacking$ True | "
                        "SubAbility$ DBDelayTrig\n"
                        "SVar:DBDelayTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | "
                        "Execute$ TrigReturn | ConditionDefined$ RememberedLKI | ConditionPresent$ Card | "
                        "ConditionZone$ Battlefield | RememberObjects$ RememberedLKI | SubAbility$ DBCleanup\n"
                        "SVar:TrigReturn:DB$ ChangeZone | Defined$ DelayTriggerRememberedLKI | "
                        "Origin$ Battlefield | Destination$ Hand\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        // A player counter, then a chosen number (its max reads that counter), then a gate on the chosen number.
        {QStringLiteral("Localized Destruction"),
         QStringLiteral("Name:Localized Destruction\nManaCost:3 W W\nTypes:Sorcery\n"
                        "A:SP$ PutCounter | Defined$ You | CounterType$ ENERGY | SubAbility$ DBChooseNumber\n"
                        "SVar:DBChooseNumber:DB$ ChooseNumber | Max$ Count$YourCountersEnergy | "
                        "ListTitle$ Choose amount of energy to pay | SubAbility$ DBPumpAll\n"
                        "SVar:DBPumpAll:DB$ PumpAll | ConditionCheckSVar$ X | UnlessCost$ Mandatory PayEnergy<X> | "
                        "UnlessPayer$ You | UnlessSwitched$ True | ValidCards$ Creature.YouCtrl+powerEQX | "
                        "KW$ Indestructible | SubAbility$ DBDestroyAll\n"
                        "SVar:X:Count$ChosenNumber\n"
                        "SVar:DBDestroyAll:DB$ DestroyAll | ValidCards$ Creature\n")},
        // A +1/+1 counter, then a mana amount read from this creature's power and a gate on the triggering spell.
        {QStringLiteral("Molten-Core Maestro"),
         QStringLiteral("Name:Molten-Core Maestro\nManaCost:1 R\nTypes:Creature Goblin Bard\nPT:2/2\nK:Menace\n"
                        "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
                        "Execute$ TrigPutCounter | TriggerZones$ Battlefield\n"
                        "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | "
                        "CounterNum$ 1 | SubAbility$ DBMana\n"
                        "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Y | ConditionCheckSVar$ X | "
                        "ConditionSVarCompare$ GE5\n"
                        "SVar:X:TriggeredCard$CastTotalManaSpent\n"
                        "SVar:Y:Count$CardPower\n")},
        // PeekAndReveal imprints the revealed card, then the exile gate reads its mana value against the die result.
        {QStringLiteral("Priority Boarding"),
         QStringLiteral("Name:Priority Boarding\nManaCost:2 R\nTypes:Enchantment\n"
                        "T:Mode$ RolledDie | ValidPlayer$ You | ResolvedLimit$ 1 | Execute$ TrigReveal | "
                        "TriggerZones$ Battlefield\n"
                        "SVar:TrigReveal:DB$ PeekAndReveal | NoPeek$ True | ImprintRevealed$ True | "
                        "SubAbility$ DBExile\n"
                        "SVar:DBExile:DB$ ChangeZone | ConditionDefined$ Imprinted | "
                        "ConditionPresent$ Card.cmcLTX | Optional$ True | Defined$ Imprinted | "
                        "RememberChanged$ True | Origin$ Library | Destination$ Exile | SubAbility$ DBEffect\n"
                        "SVar:DBEffect:DB$ Effect | StaticAbilities$ STPlay | RememberObjects$ Remembered | "
                        "SubAbility$ DBCleanup\n"
                        "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | "
                        "AffectedZone$ Exile\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearImprinted$ True\n"
                        "SVar:X:TriggerCount$Result\n")},
        // A name is chosen, the hand revealed and remembered, then the search gate reads both: the chosen name
        // changes no permanent, so the earlier NameCard link does not disturb it.
        {QStringLiteral("Isperia the Inscrutable"),
         QStringLiteral("Name:Isperia the Inscrutable\nManaCost:1 W W U U\nTypes:Legendary Creature Sphinx\n"
                        "PT:3/6\nK:Flying\n"
                        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | CombatDamage$ True | "
                        "Execute$ TrigNameCard | TriggerZones$ Battlefield\n"
                        "SVar:TrigNameCard:DB$ NameCard | Defined$ You | AILogic$ MostProminentInHumanDeck | "
                        "SubAbility$ DBRevealHand\n"
                        "SVar:DBRevealHand:DB$ RevealHand | Defined$ TriggeredTarget | RememberRevealed$ True | "
                        "SubAbility$ DBChangeZone\n"
                        "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Library | Destination$ Hand | "
                        "ChangeType$ Creature.withFlying+YouCtrl | ChangeNum$ 1 | Shuffle$ True | "
                        "ConditionDefined$ Remembered | ConditionPresent$ Card.NamedCard | "
                        "ConditionCompare$ GE1 | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        // RemoveCounter then a gate on the counters it removed, from the permanent itself.
        {QStringLiteral("Evolved Spinoderm"),
         QStringLiteral("Name:Evolved Spinoderm\nManaCost:2 G G\nTypes:Creature Phyrexian Beast\nPT:5/5\n"
                        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                        "Execute$ TrigRemoveCtr\n"
                        "SVar:TrigRemoveCtr:DB$ RemoveCounter | Defined$ Self | CounterType$ OIL | "
                        "CounterNum$ 1 | SubAbility$ DBSacrifice\n"
                        "SVar:DBSacrifice:DB$ Sacrifice | ConditionDefined$ Self | "
                        "ConditionPresent$ Card.counters_EQ0_OIL\n")},
        {QStringLiteral("Tourach's Gate"),
         QStringLiteral("Name:Tourach's Gate\nManaCost:1 B B\nTypes:Enchantment Aura\n"
                        "A:AB$ PutCounter | Cost$ Sac<1/Thrull> | Defined$ Self | CounterType$ TIME | "
                        "CounterNum$ 3\n"
                        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | "
                        "Execute$ TrigSubCounter\n"
                        "SVar:TrigSubCounter:DB$ RemoveCounter | Defined$ Self | CounterType$ TIME | "
                        "CounterNum$ 1 | SubAbility$ Sac\n"
                        "SVar:Sac:DB$ Sacrifice | ConditionPresent$ Card.Self+counters_EQ0_TIME\n")},
    };
    return cards.value(QString::fromLatin1(name));
}

} // namespace

TEST(T8_222ConditionGates, CounterGateAfterTheCounterItReads)
{
    const QStringList floodgates = reasonsFor(card("Test Floodgates"));
    EXPECT_TRUE(floodgates.isEmpty()) << floodgates.join(' ').toStdString();
}

// Still manual: the draw reads what the sacrifice remembered, and the server refuses that after a sacrifice that may
// be skipped (rememberedReadersBound). The support check says the same since #3522.
TEST(T8_222ConditionGates, CounterGateBeforeADrawThatReadsTheSacrificeStaysManual)
{
    for (const char *name : {"Charitable Levy", "Daredevil Dragster"}) {
        const QStringList reasons = reasonsFor(card(name));
        EXPECT_TRUE(has(reasons, QStringLiteral("condition:after-putcounter")))
            << name << ": " << reasons.join(' ').toStdString();
    }
}

// The gate after the counter and the choice is fine. The energy to pay is the chosen number, though, and an
// UnlessCost$ is asked before the ChooseNumber link has run, so only that keeps the card manual.
TEST(T8_222ConditionGates, GateAfterAPlayerCounterAndAChoice)
{
    const QStringList reasons = reasonsFor(card("Localized Destruction"));
    EXPECT_EQ(reasons, QStringList{QStringLiteral("unless:cost:ChosenNumber")}) << reasons.join(' ').toStdString();
}

// The server plans the source's own +1/+1 counter ahead of the amount, so the power the mana is counted from already
// includes it (t8-679).
TEST(T8_222ConditionGates, GateAfterASelfCounterAndAComputedManaAmountIsRead)
{
    const QStringList reasons = reasonsFor(card("Molten-Core Maestro"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("condition:after-putcounter"))) << reasons.join(' ').toStdString();
}

TEST(T8_222ConditionGates, GateOnTheCardAnEarlierPeekAndRevealImprinted)
{
    const QStringList reasons = reasonsFor(card("Priority Boarding"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

TEST(T8_222ConditionGates, GateOnTheNameAnEarlierNameCardChose)
{
    const QStringList reasons = reasonsFor(card("Isperia the Inscrutable"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}

// Still manual: ChangeCombatants reads only Self/Targeted (its server handler never resolves a Remembered set), and
// MakeCard's RememberMade card is not planned, so the gate on it can't be measured when the chain is planned.
TEST(T8_222ConditionGates, GateOnTheCardAnEarlierMakeCardMadeStaysManual)
{
    const QStringList reasons = reasonsFor(card("Kari Zev, Crew of Two"));
    EXPECT_TRUE(has(reasons, QStringLiteral("defined:ChangeCombatants.Remembered"))) << reasons.join(' ').toStdString();
    EXPECT_TRUE(has(reasons, QStringLiteral("condition:after-makecard"))) << reasons.join(' ').toStdString();
}

TEST(T8_222ConditionGates, GateOnTheCountersAnEarlierRemoveCounterRemoved)
{
    const QStringList spinoderm = reasonsFor(card("Evolved Spinoderm"));
    EXPECT_TRUE(spinoderm.isEmpty()) << spinoderm.join(' ').toStdString();
    const QStringList gate = reasonsFor(card("Tourach's Gate"));
    EXPECT_TRUE(gate.isEmpty()) << gate.join(' ').toStdString();
}
