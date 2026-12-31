/** @file train_t8_619_voting_test.cpp
 *  @brief T8-619: voting leftovers. Made-up scripts from the real cards.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}
} // namespace

// Bustle: a sorcery's PumpAll followed by an optional turn-face-up pick among your face-down creatures.
TEST(T8_619Voting, BustleTurnFaceUpPickIsSupported)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:B\nManaCost:4 RG RG\nTypes:Sorcery\n"
                       "A:SP$ PumpAll | ValidCards$ Creature.YouCtrl | NumAtt$ +2 | NumDef$ +2 | KW$ Trample | "
                       "SubAbility$ DBTurnFaceUp\n"
                       "SVar:DBTurnFaceUp:DB$ SetState | Optional$ True | Choices$ Creature.faceDown+YouCtrl | "
                       "ChoiceTitle$ Select a face-down creature you control | Mode$ TurnFaceUp\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// Ugin's Mastery: the same pick as an attack trigger behind a CheckSVar gate.
TEST(T8_619Voting, UginsMasteryAttackTriggerTurnFaceUpIsSupported)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:U\nManaCost:4\nTypes:Enchantment\n"
        "T:Mode$ AttackersDeclared | ValidAttackers$ Creature.YouCtrl | Execute$ TrigState | "
        "TriggerZones$ Battlefield | CheckSVar$ PackTactics | SVarCompare$ GE6 | NoResolvingCheck$ True\n"
        "SVar:TrigState:DB$ SetState | Choices$ Creature.faceDown+YouCtrl | ChoiceTitle$ Select | Mode$ TurnFaceUp\n"
        "SVar:PackTactics:Count$Valid Creature.attacking$CardPower\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

// A Choices pick on any other SetState mode has no plan on the server and stays refused.
TEST(T8_619Voting, ChoicesPickOnOtherSetStateModesStaysRefused)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\n"
                                   "A:SP$ SetState | Choices$ Creature.faceDown+YouCtrl | Mode$ Transform\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:SetState.Choices"))) << reasons.join(", ").toStdString();
}

// Grudge Keeper: the server fires Mode$ Vote when a vote ends and keeps who voted differently. Only that trigger has
// the list, so another trigger that names it stays refused.
TEST(T8_619Voting, OnlyAVoteTriggerReadsWhoVotedDifferently)
{
    const QString card =
        QStringLiteral("Name:G\nManaCost:1 B\nTypes:Creature Zombie\nPT:2/1\nT:%1 | Execute$ TrigLoseLife\n"
                       "SVar:TrigLoseLife:DB$ LoseLife | Defined$ TriggeredOpponentVotedDiff | LifeAmount$ 2\n");
    const QStringList vote =
        faceReasons(card.arg(QStringLiteral("Mode$ Vote | TriggerZones$ Battlefield | List$ OppVotedDiff")));
    EXPECT_TRUE(vote.isEmpty()) << vote.join(", ").toStdString();
    const QStringList enters = faceReasons(
        card.arg(QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self")));
    EXPECT_TRUE(enters.contains(QStringLiteral("defined:LoseLife.TriggeredOpponentVotedDiff")))
        << enters.join(", ").toStdString();
}
