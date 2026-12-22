// T8-221 (part 3 of 7): condition gates that read what an earlier link or an earlier resolve remembered, plus the
// `condition:after-<api>` refusals carried over from part 1 (destroy, damage, dig, counter).
//
// The gate is measured when the link is planned. A `ConditionCheckSVar$` that reads `Remembered` is readable when the
// cards are known: planned by an earlier link of the same chain, or stored on the source permanent by another
// ability of the same face. The fixtures below are the in-scope cards' scripts, trimmed to the links that carry the
// gate. Kept verbatim otherwise.

#include <QMap>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/link_facts.h>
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

/// True when @p reasons names an `condition:after-<api>` refusal.
bool afterReason(const QStringList &reasons)
{
    for (const QString &reason : reasons) {
        if (reason.startsWith(QLatin1String("condition:after-"))) {
            return true;
        }
    }
    return false;
}

// The in-scope cards, trimmed to the links that carry the gate. Kept verbatim otherwise.
const QMap<QString, QString> &inScopeCards()
{
    static const QMap<QString, QString> cards = {
        // The Play link reads the card the same face exiled and remembered in an earlier resolve: the source
        // permanent keeps it, so the size is known.
        {QStringLiteral("Spell Queller"),
         QStringLiteral("Name:Spell Queller\nManaCost:1 W U\nTypes:Creature Spirit\nPT:2/3\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigExile\n"
                        "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | "
                        "Execute$ TrigPlay\n"
                        "SVar:TrigExile:DB$ ChangeZone | TargetType$ Spell | ValidTgts$ Card.cmcLE4 | TgtZone$ Stack | "
                        "Origin$ Stack | Destination$ Exile | IsCurse$ True | RememberChanged$ True\n"
                        "SVar:TrigPlay:DB$ Play | Defined$ Remembered.ExiledWithSource | Controller$ RememberedOwner | "
                        "ValidSA$ Spell | WithoutManaCost$ True | Optional$ True | ConditionCheckSVar$ X | "
                        "ConditionSVarCompare$ EQ1 | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Remembered$Amount\n")},
        // The reflexive trigger reads the Equipment the parent Dig put onto the battlefield and remembered.
        {QStringLiteral("Gilgamesh, Master-at-Arms"),
         QStringLiteral(
             "Name:Gilgamesh, Master-at-Arms\nManaCost:2 W\nTypes:Legendary Creature Human Samurai\nPT:3/3\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
             "Execute$ TrigDig\n"
             "SVar:TrigDig:DB$ Dig | DigNum$ 6 | ChangeValid$ Equipment | ChangeNum$ Any | RestRandomOrder$ True | "
             "DestinationZone$ Battlefield | RememberChanged$ True | SubAbility$ DBImmediateTrigger\n"
             "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | Execute$ TrigChoose | "
             "ConditionDefined$ Remembered | ConditionPresent$ Equipment | ConditionCompare$ GE1\n"
             "SVar:TrigChoose:DB$ ChooseCard | Choices$ Creature.Samurai+YouCtrl | Amount$ 1 | "
             "ConditionDefined$ Remembered | ConditionPresent$ Equipment | ConditionCompare$ GE1 | "
             "SubAbility$ DBAttach\n"
             "SVar:DBAttach:DB$ Attach | Choices$ Equipment.YouCtrl+IsRemembered | Defined$ ChosenCard | "
             "Optional$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        // The gate on the first link's target after that link dealt damage: damage changes neither the printed
        // keyword the selector reads nor where the creature is.
        {QStringLiteral("Burn the Impure"),
         QStringLiteral("Name:Burn the Impure\nManaCost:1 R\nTypes:Instant\n"
                        "A:SP$ DealDamage | NumDmg$ 3 | ValidTgts$ Creature | SubAbility$ DBDamage\n"
                        "SVar:DBDamage:DB$ DealDamage | Defined$ TargetedController | NumDmg$ 3 | "
                        "ConditionDefined$ Targeted | ConditionPresent$ Creature.withInfect\n")},
        // The Discard remembers the two cards, then the PutCounter gate reads a property of them: the guard is
        // handed the planned set and re-reads the count at step time.
        {QStringLiteral("Rowdy Crew"),
         QStringLiteral("Name:Rowdy Crew\nManaCost:2 R R\nTypes:Creature Human Pirate\nPT:3/3\nK:Trample\n"
                        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                        "Execute$ TrigDraw\n"
                        "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ 3 | SubAbility$ DBDiscard\n"
                        "SVar:DBDiscard:DB$ Discard | NumCards$ 2 | Mode$ Random | Defined$ You | "
                        "RememberDiscarded$ True | SubAbility$ DBPutCounter\n"
                        "SVar:DBPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | "
                        "ConditionCheckSVar$ SameType | ConditionSVarCompare$ EQ2 | SubAbility$ DBCleanup\n"
                        "SVar:SameType:Remembered$SharesCardTypes\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n")},
        // The return link remembers the target, and the counter gate reads a property of the remembered cards.
        {QStringLiteral("Essence Flux"),
         QStringLiteral("Name:Essence Flux\nManaCost:U\nTypes:Instant\n"
                        "A:SP$ ChangeZone | ValidTgts$ Creature.YouCtrl | Origin$ Battlefield | Destination$ Exile | "
                        "RememberTargets$ True | SubAbility$ DBReturn\n"
                        "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ All | "
                        "Destination$ Battlefield | SubAbility$ DBPutCounter\n"
                        "SVar:DBPutCounter:DB$ PutCounter | CounterType$ P1P1 | CounterNum$ 1 | "
                        "Defined$ Remembered | ConditionCheckSVar$ X | SubAbility$ DBCleanup\n"
                        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                        "SVar:X:Remembered$Valid Spirit\n")},
    };
    return cards;
}

QString card(const char *name)
{
    return inScopeCards().value(QString::fromLatin1(name));
}

} // namespace

// The source permanent remembers the exiled spell from the earlier resolve; the Play gate reads that stored set.
TEST(T8_221ConditionGates, StoredRememberedAmountIsReadable)
{
    EXPECT_FALSE(has(reasonsFor(card("Spell Queller")), QStringLiteral("condition:Remembered")))
        << reasonsFor(card("Spell Queller")).join(' ').toStdString();
}

// The reflexive trigger runs in the same resolve as the Dig, so the set the Dig planned is in hand.
TEST(T8_221ConditionGates, ReflexiveTriggerSeesTheParentChainsRememberedCards)
{
    EXPECT_FALSE(
        has(reasonsFor(card("Gilgamesh, Master-at-Arms")), QStringLiteral("condition:Remembered-without-producer")))
        << reasonsFor(card("Gilgamesh, Master-at-Arms")).join(' ').toStdString();
}

// The PutCounter gate reads a property of the cards an earlier Discard planned: the guard is handed the set and
// re-reads the count when the step runs, so it may read the cards, not only their size.
TEST(T8_221ConditionGates, AGateReadsThePlannedSetsPropertiesWhenTheGuardIsReread)
{
    EXPECT_FALSE(afterReason(reasonsFor(card("Rowdy Crew")))) << reasonsFor(card("Rowdy Crew")).join(' ').toStdString();
    EXPECT_FALSE(afterReason(reasonsFor(card("Essence Flux"))))
        << reasonsFor(card("Essence Flux")).join(' ').toStdString();
}

// Still manual: the gate on the target after damage reads a keyword selector, which the link facts cannot prove
// damage leaves alone (a static could tie the keyword to state the table does not see).
TEST(T8_221ConditionGates, GateOnTheTargetAfterDamageStaysManual)
{
    EXPECT_TRUE(afterReason(reasonsFor(card("Burn the Impure"))))
        << reasonsFor(card("Burn the Impure")).join(' ').toStdString();
}

// A Repeat's subchain runs in the same resolve: the cards it remembers are planned, so the gate after the Repeat
// may read their properties.
TEST(T8_221ConditionGates, ARepeatThatRemembersPlansItsSetForTheNextLink)
{
    const QString script =
        QStringLiteral("Name:Test Repeat Memory\nTypes:Sorcery\n"
                       "A:SP$ Repeat | RepeatSubAbility$ DBDig | RepeatOptional$ True | SubAbility$ DBPlay\n"
                       "SVar:DBDig:DB$ Dig | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
                       "RememberChanged$ True\n"
                       "SVar:DBPlay:DB$ Play | Defined$ Remembered | ValidSA$ Spell | Optional$ True | "
                       "ConditionCheckSVar$ X | ConditionSVarCompare$ LE13\n"
                       "SVar:X:Remembered$CardManaCost\n");
    EXPECT_FALSE(has(reasonsFor(script), QStringLiteral("condition:Remembered")))
        << reasonsFor(script).join(' ').toStdString();
}

// A remembered amount with no producer at all (no earlier remembering link, nothing stored on the face) is still
// refused: the guard would have no set to read.
TEST(T8_221ConditionGates, RememberedAmountWithoutAnyProducerStaysManual)
{
    const QString script = QStringLiteral("Name:Test Lonely Remembered\nTypes:Sorcery\n"
                                          "A:SP$ Play | Defined$ Remembered | WithoutManaCost$ True | "
                                          "ConditionCheckSVar$ X | ConditionSVarCompare$ EQ1\n"
                                          "SVar:X:Remembered$Amount\n");
    EXPECT_TRUE(has(reasonsFor(script), QStringLiteral("condition:Remembered")))
        << reasonsFor(script).join(' ').toStdString();
}
