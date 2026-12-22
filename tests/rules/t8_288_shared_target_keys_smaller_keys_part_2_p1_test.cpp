// t8-288 part 1 (Shared target keys: smaller keys): the shared target-key gate reads a Fight's
// TargetsWithoutSameCreatureType, a Pump's ThisDefinedAndTgts$ Self, and a Vote's stack target (TgtZone$ Stack with
// TargetType$ Spell). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>

using namespace rules;

namespace
{

QStringList reasonsOf(const QString &abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + abilities;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? support.vetoReasons : support.abilities[0].reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", "));
}

bool supported(const QString &abilities)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:B\nTypes:Sorcery\n") + abilities;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

} // namespace

// Rivals' Duel: two target creatures that share no creature type. The shared gate reads the flag; the server
// compares the drawn targets' creature types.
TEST(SharedTargetKeysSmallerPart2, FightReadsTargetsWithoutSameCreatureType)
{
    const QString duel = QStringLiteral("A:SP$ Fight | ValidTgts$ Creature | TargetsWithoutSameCreatureType$ True | "
                                        "TargetMin$ 2 | TargetMax$ 2");
    EXPECT_TRUE(supported(duel)) << joined(reasonsOf(duel)).toStdString();

    // Only the True flag is a restriction the server reads.
    const QString off = QStringLiteral("A:SP$ Fight | ValidTgts$ Creature | TargetsWithoutSameCreatureType$ False | "
                                       "TargetMin$ 2 | TargetMax$ 2");
    EXPECT_TRUE(reasonsOf(off).contains(QStringLiteral("param:Fight.TargetsWithoutSameCreatureType")))
        << joined(reasonsOf(off)).toStdString();

    // It constrains the link's own arrows, so a link with no ValidTgts$ keeps the reason.
    const QString noTarget = QStringLiteral("A:SP$ Fight | Defined$ Self | TargetsWithoutSameCreatureType$ True");
    EXPECT_TRUE(reasonsOf(noTarget).contains(QStringLiteral("param:Fight.TargetsWithoutSameCreatureType")))
        << joined(reasonsOf(noTarget)).toStdString();
}

// Ballroom Brawlers: the pump also applies to the source, beside up to one other target. The handler appends the
// source permanent to the pumped subjects.
TEST(SharedTargetKeysSmallerPart2, PumpReadsThisDefinedAndTgtsSelf)
{
    const QString brawlers = QStringLiteral("A:SP$ Pump | ValidTgts$ Creature.Other+YouCtrl | TargetMin$ 0 | "
                                            "TargetMax$ 1 | ThisDefinedAndTgts$ Self | NumAtt$ +1 | NumDef$ +1");
    EXPECT_TRUE(supported(brawlers)) << joined(reasonsOf(brawlers)).toStdString();

    // Only Self is read.
    const QString other = QStringLiteral("A:SP$ Pump | ValidTgts$ Creature | ThisDefinedAndTgts$ Targeted | NumAtt$ +1");
    EXPECT_TRUE(reasonsOf(other).contains(QStringLiteral("param:Pump.ThisDefinedAndTgts")))
        << joined(reasonsOf(other)).toStdString();

    // The source joins the link's targets, so the link must have one.
    const QString noTarget = QStringLiteral("A:SP$ Pump | Defined$ Self | ThisDefinedAndTgts$ Self | NumAtt$ +1");
    EXPECT_TRUE(reasonsOf(noTarget).contains(QStringLiteral("param:Pump.ThisDefinedAndTgts")))
        << joined(reasonsOf(noTarget)).toStdString();
}

// Mass Diminish / Polymorphist's Jest / Quick Draw: an AnimateAll may animate the matching permanents of one
// targeted player; the handler scopes ValidCards$ to that player.
TEST(SharedTargetKeysSmallerPart2, AnimateAllReadsOneTargetedPlayer)
{
    const QString diminish = QStringLiteral("A:SP$ AnimateAll | ValidTgts$ Player | ValidCards$ Creature | "
                                            "Power$ 1 | Toughness$ 1 | Duration$ UntilYourNextTurn");
    EXPECT_TRUE(supported(diminish)) << joined(reasonsOf(diminish)).toStdString();

    const QString quick = QStringLiteral("A:SP$ AnimateAll | ValidTgts$ Opponent | "
                                         "ValidCards$ Creature.TargetedPlayerCtrl | "
                                         "RemoveKeywords$ First Strike & Double Strike");
    EXPECT_TRUE(supported(quick)) << joined(reasonsOf(quick)).toStdString();

    // A card target stays manual: AnimateAll acts on a whole set, not on one card.
    const QString card = QStringLiteral("A:SP$ AnimateAll | ValidTgts$ Creature | ValidCards$ Creature | "
                                        "Power$ 1 | Toughness$ 1");
    EXPECT_TRUE(reasonsOf(card).contains(QStringLiteral("target:unexpected")))
        << joined(reasonsOf(card)).toStdString();

    // More than one arrow is not read either.
    const QString two = QStringLiteral("A:SP$ AnimateAll | ValidTgts$ Player | TargetMax$ 2 | ValidCards$ Creature | "
                                       "Power$ 1 | Toughness$ 1");
    EXPECT_TRUE(reasonsOf(two).contains(QStringLiteral("target:unexpected")))
        << joined(reasonsOf(two)).toStdString();
}

// Split Decision: a vote may name the spell it votes on. Vote routes TgtZone$ Stack; any other zone stays manual.
TEST(SharedTargetKeysSmallerPart2, VoteReadsAStackTarget)
{
    EXPECT_EQ(targetZoneRoute(QStringLiteral("Vote")), QStringList{QStringLiteral("Stack")});
    const QString vote = QStringLiteral("A:SP$ Vote | ValidTgts$ Instant,Sorcery | TgtZone$ Stack | "
                                        "TargetType$ Spell | Defined$ Player | Choices$ A,B\n"
                                        "SVar:A:DB$ Nothing\nSVar:B:DB$ Nothing");
    EXPECT_TRUE(supported(vote)) << joined(reasonsOf(vote)).toStdString();

    // The vote's arrow is the choice's `Defined$ Targeted` (Split Decision counters or copies the voted spell).
    const QString counterVote =
        QStringLiteral("A:SP$ Vote | ValidTgts$ Instant,Sorcery | TgtZone$ Stack | TargetType$ Spell | "
                       "Defined$ Player | Choices$ A,B\nSVar:A:DB$ Counter | Defined$ Targeted\n"
                       "SVar:B:DB$ Nothing");
    EXPECT_TRUE(supported(counterVote)) << joined(reasonsOf(counterVote)).toStdString();

    // Another zone is not routed for a vote.
    const QString graveyard = QStringLiteral("A:SP$ Vote | ValidTgts$ Creature | TgtZone$ Graveyard | "
                                             "Defined$ Player | Choices$ A,B\nSVar:A:DB$ Nothing\nSVar:B:DB$ Nothing");
    EXPECT_TRUE(reasonsOf(graveyard).contains(QStringLiteral("param:Vote.TgtZone")))
        << joined(reasonsOf(graveyard)).toStdString();
}
