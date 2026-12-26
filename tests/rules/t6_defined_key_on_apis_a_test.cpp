// T6-DEFINED-KEY-ON-APIS-A: APIs whose allow set lacks `Defined$` / `DefinedCards$`, or still refuses some of its
// forms, while the shared Defined machinery reads the value. This pass covers the remaining target player forms of
// ChangeZoneAll and Branch's restatement, and pins the APIs whose resolver does not read Defined$ at all (they need
// their handler, not the support check). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const QString &line, const QString &extra = {})
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + line + QLatin1Char('\n') + extra;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no-ability")} : support.abilities.first().reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.isEmpty() ? QStringLiteral("(none)") : reasons.join(QStringLiteral(", "));
}

bool has(const QStringList &reasons, const QString &reason)
{
    return reasons.contains(reason);
}
} // namespace

TEST(DefinedKeyOnApisA, ChangeZoneAllReadsTheTargetPlayersTheResolverNames)
{
    // Nurgle's Conscription: the ChangeZone that moved a card from an opponent's graveyard names that player as the
    // owner of its target, and ChangeZoneAll exiles their graveyard. definedresolver::resolvePlayers reads it.
    const QStringList owner =
        reasonsFor(QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature.OppOwn | Origin$ Graveyard | "
                                  "Destination$ Battlefield | SubAbility$ DBChangeZoneAll"),
                   QStringLiteral("SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Defined$ TargetedOwner | "
                                  "ChangeType$ Card | Origin$ Graveyard | Destination$ Exile"));
    EXPECT_FALSE(has(owner, QStringLiteral("param:ChangeZoneAll.Defined"))) << joined(owner).toStdString();
    // The target and the caster together, and the target or its controller, come from the same resolver.
    const QStringList andYou =
        reasonsFor(QStringLiteral("A:SP$ ChangeZone | ValidTgts$ Creature.OppOwn | Origin$ Graveyard | "
                                  "Destination$ Battlefield | SubAbility$ DBChangeZoneAll"),
                   QStringLiteral("SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Defined$ TargetedAndYou | "
                                  "ChangeType$ Card | Origin$ Graveyard | Destination$ Exile"));
    EXPECT_FALSE(has(andYou, QStringLiteral("param:ChangeZoneAll.Defined"))) << joined(andYou).toStdString();
    // A player form no resolver reads stays manual.
    const QStringList noted = reasonsFor(QStringLiteral("A:SP$ ChangeZoneAll | Defined$ Player.NotedForExileDraw | "
                                                        "Origin$ Hand | Destination$ Exile | ChangeType$ Card"));
    EXPECT_TRUE(has(noted, QStringLiteral("param:ChangeZoneAll.Defined"))) << joined(noted).toStdString();
}

TEST(DefinedKeyOnApisA, BranchReadsDefinedAsARestatementForItsArms)
{
    // Vexing Radgull: a Branch is pure flow control. It acts on nothing itself, and each arm is checked as its own
    // chain in the same scope, so Defined$ is a restatement, not a subject the Branch uses.
    const QStringList triggered =
        reasonsFor(QStringLiteral("A:SP$ Branch | Defined$ TriggeredTarget | BranchConditionSVar$ X | "
                                  "BranchConditionSVarCompare$ EQ0 | TrueSubAbility$ DBTrue | "
                                  "FalseSubAbility$ DBFalse"),
                   QStringLiteral("SVar:X:Number$1\nSVar:DBTrue:DB$ GainLife | LifeAmount$ 1\n"
                                  "SVar:DBFalse:DB$ LoseLife | Defined$ You | LifeAmount$ 1"));
    EXPECT_FALSE(has(triggered, QStringLiteral("param:Branch.Defined"))) << joined(triggered).toStdString();
    // A form neither the card reader nor the player reader knows stays manual.
    const QStringList bogus = reasonsFor(QStringLiteral("A:SP$ Branch | Defined$ NotAThing | BranchConditionSVar$ X | "
                                                        "BranchConditionSVarCompare$ EQ0 | TrueSubAbility$ DBTrue"),
                                         QStringLiteral("SVar:X:Number$1\nSVar:DBTrue:DB$ GainLife | LifeAmount$ 1"));
    EXPECT_TRUE(has(bogus, QStringLiteral("param:Branch.Defined"))) << joined(bogus).toStdString();
}

TEST(DefinedKeyOnApisA, DefinedNamingOnePlayerIsRead)
{
    // #2924 and #2977: these APIs act for the one player Defined$ names.
    for (const char *link : {"SVar:DBNext:DB$ Amass | Type$ Goblin | Num$ 2 | Defined$ TargetedController",
                             "SVar:DBNext:DB$ Incubate | Defined$ TargetedController | Amount$ 2"}) {
        const QStringList reasons = reasonsFor(
            QStringLiteral("A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBNext"), QString::fromLatin1(link));
        EXPECT_TRUE(reasons.isEmpty()) << link << ' ' << joined(reasons).toStdString();
    }
    for (const char *line : {"A:SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ You | PeekAmount$ 1",
                             "A:SP$ TapAll | ValidCards$ Creature | Defined$ You"}) {
        const QStringList reasons = reasonsFor(QString::fromLatin1(line));
        EXPECT_TRUE(reasons.isEmpty()) << line << ' ' << joined(reasons).toStdString();
    }
}

TEST(DefinedKeyOnApisA, HandlerLimitedDefinedFormsStayManual)
{
    // Forms that stay refused: a word that names several players, a chosen card for Assimilate, or `Targeted` on a
    // PumpAll with no target (read since #2977 when an earlier link has one).
    const auto refused = [](const QStringList &reasons, const QString &want) { return reasons.contains(want); };
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ Amass | Type$ Goblin | Num$ 2 | "
                                                  "Defined$ Player")),
                        QStringLiteral("param:Amass.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ Assimilate | Defined$ ChosenCard")),
                        QStringLiteral("param:Assimilate.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ Incubate | Defined$ Player | Amount$ 2")),
                        QStringLiteral("param:Incubate.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ PeekAndReveal | ValidTgts$ Opponent | Defined$ Player | "
                                                  "PeekAmount$ 1")),
                        QStringLiteral("param:PeekAndReveal.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ PumpAll | ValidCards$ Creature | Defined$ Targeted | "
                                                  "NumAtt$ 1")),
                        QStringLiteral("param:PumpAll.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ RollDice | Defined$ Player | Sides$ 20")),
                        QStringLiteral("param:RollDice.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ TapAll | ValidCards$ Creature | Defined$ Player")),
                        QStringLiteral("param:TapAll.Defined")));
    EXPECT_TRUE(refused(reasonsFor(QStringLiteral("A:SP$ UntapAll | ValidCards$ Creature | Defined$ Opponent")),
                        QStringLiteral("param:UntapAll.Defined")));
}
