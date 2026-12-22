// t8-290 part 3 (Shared target keys: smaller keys): a Defined$ that names the effect's own card may sit beside a
// ValidTgts$ that only names a player (a count, an unless-cost payer, a chooser), and Pump's source joins its targets
// through ThisDefinedAndTgts$ Self. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}
} // namespace

// Gideon, Champion of Justice / Sting, Bilbo's Sword / Urza, Academy Headmaster: "put a loyalty counter on CARDNAME
// for each creature target opponent controls". The player target only feeds the X count; the counter goes on Self.
TEST(T8290SharedTargetKeysPart2P3, PutCounterReadsSelfBesideATargetedPlayer)
{
    const QString gideon =
        QStringLiteral("A:AB$ PutCounter | Cost$ AddCounter<1/LOYALTY> | Defined$ Self | CounterType$ LOYALTY | "
                       "CounterNum$ X | ValidTgts$ Opponent | TgtPrompt$ Select which target opponent's creatures to "
                       "count | Planeswalker$ True\n"
                       "SVar:X:TargetedPlayer$CreaturesInPlay");
    const QStringList reasons = reasonsOf(gideon);
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:PutCounter.with-ValidTgts")))
        << joined(reasons).toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("valid:Player"))) << joined(reasons).toStdString();
}

// Athreos, God of Passage / Pia's Revolution: the card returns from the graveyard unless target opponent pays. The
// opponent is the unless-cost payer, not the card the move acts on. (Both cards keep `DefinedPlayer$` as another
// reason, so this covers the shared target shape, not the whole card.)
TEST(T8290SharedTargetKeysPart2P3, ChangeZoneReadsTheTriggeredCardBesideAnOpponentTarget)
{
    const QString athreos =
        QStringLiteral("T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                       "ValidCard$ Creature.YouOwn+Other | TriggerZones$ Battlefield | Execute$ TrigReturn\n"
                       "SVar:TrigReturn:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
                       "Destination$ Hand | UnlessCost$ PayLife<3> | UnlessPayer$ Targeted | ValidTgts$ Opponent | "
                       "IsCurse$ True | Hidden$ True");
    const QStringList reasons = reasonsOf(athreos);
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:ChangeZone.with-ValidTgts")))
        << joined(reasons).toStdString();
}

// Razorgrass Invoker: "CARDNAME and up to one other target creature each get +3/+3". ThisDefinedAndTgts$ Self makes
// the source one more subject, so the Defined$ Self part names nothing the handler would miss.
TEST(T8290SharedTargetKeysPart2P3, PumpReadsSelfCoveredByThisDefinedAndTgts)
{
    const QString invoker =
        QStringLiteral("A:AB$ Pump | Cost$ 8 | Defined$ Self | ValidTgts$ Creature.Other | TargetMin$ 0 | "
                       "TargetMax$ 1 | ThisDefinedAndTgts$ Self | NumAtt$ +3 | NumDef$ +3");
    const QStringList reasons = reasonsOf(invoker);
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Pump.with-ValidTgts"))) << joined(reasons).toStdString();

    // Without ThisDefinedAndTgts$ the handler pumps only the target, so Defined$ Self stays manual.
    const QString bare = QStringLiteral("A:AB$ Pump | Defined$ Self | ValidTgts$ Creature | NumAtt$ +1");
    EXPECT_TRUE(reasonsOf(bare).contains(QStringLiteral("defined:Pump.with-ValidTgts")))
        << joined(reasonsOf(bare)).toStdString();
}

// Sting, Bilbo's Sword: a hone counter's rules meaning (each one grants +1/+0 to the equipped creature) is not
// modelled, so an explicit HONE counter stays manual instead of reading as automated.
TEST(T8290SharedTargetKeysPart2P3, HoneCountersStayManual)
{
    const QString hone = QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                        "ValidCard$ Card.Self | Execute$ TrigPutCounter\n"
                                        "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Opponent | Defined$ Self | "
                                        "CounterType$ HONE | CounterNum$ X\n"
                                        "SVar:X:ThisTargetedPlayer$Valid Creature.YouCtrl");
    EXPECT_TRUE(reasonsOf(hone).contains(QStringLiteral("counter:PutCounter.hone")))
        << joined(reasonsOf(hone)).toStdString();

    // A modelled counter kind on the same shape is not refused for this.
    const QString plain = QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                         "ValidCard$ Card.Self | Execute$ TrigPutCounter\n"
                                         "SVar:TrigPutCounter:DB$ PutCounter | ValidTgts$ Opponent | Defined$ Self | "
                                         "CounterType$ P1P1 | CounterNum$ X\n"
                                         "SVar:X:ThisTargetedPlayer$Valid Creature.YouCtrl");
    EXPECT_FALSE(reasonsOf(plain).contains(QStringLiteral("counter:PutCounter.hone")))
        << joined(reasonsOf(plain)).toStdString();
}

// U.S.S. Defiant, Mirror Migrant: "it and up to one target creature you control phase out". Phases reads the parts
// of `Self & Targeted` beside the link's own arrows.
TEST(T8290SharedTargetKeysPart2P3, PhasesReadsSelfBesideItsTarget)
{
    const QString defiant =
        QStringLiteral("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                       "Execute$ TrigPhaseOut\n"
                       "SVar:TrigPhaseOut:DB$ Phases | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 1 | "
                       "Defined$ Self & Targeted");
    const QStringList reasons = reasonsOf(defiant);
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Phases.with-ValidTgts"))) << joined(reasons).toStdString();
}
