// t5b-static-combat-modes: printed combat statics (Plan 5 long tail). Scripts are made-up cards in Forge syntax,
// copied from the real card lines named in each test.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoReasons(const QString &staticLine, const QString &extra = {})
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1 G\nTypes:Enchantment\nS:") + staticLine + QLatin1Char('\n') + extra;
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

/// The joined veto reasons are the actual value, so a failure names exactly what the parser refused.
void expectSupported(const QString &staticLine, const QString &extra = {})
{
    const QStringList reasons = vetoReasons(staticLine, extra);
    EXPECT_EQ(reasons.join(QLatin1Char(' ')).toStdString(), std::string()) << staticLine.toStdString();
}

/// A form the slice leaves manual: it must keep a veto reason (never be silently accepted).
void expectManual(const QString &staticLine, const QString &extra = {})
{
    EXPECT_FALSE(vetoReasons(staticLine, extra).isEmpty()) << staticLine.toStdString();
}
} // namespace

// CanBlockIfShadow (Aetherflame Wall, Heartwood Dryad, Wall of Diffusion, Aether Web): the server reads the mode when
// it judges shadow evasion, so only the shape has to be understood.
TEST(T5StaticCombatModes, CanBlockIfShadowSelf)
{
    expectSupported(
        QStringLiteral("Mode$ CanBlockIfShadow | ValidAttacker$ Creature.withShadow | ValidBlocker$ Card.Self"));
}

TEST(T5StaticCombatModes, CanBlockIfShadowEnchanted)
{
    expectSupported(QStringLiteral(
        "Mode$ CanBlockIfShadow | ValidAttacker$ Creature.withShadow | ValidBlocker$ Creature.EnchantedBy"));
}

TEST(T5StaticCombatModes, CanBlockIfShadowUnreadBlockerStaysManual)
{
    expectManual(QStringLiteral("Mode$ CanBlockIfShadow | ValidAttacker$ Creature.withShadow | ValidBlocker$ "
                                "Creature.BogusProperty"));
}

TEST(T5StaticCombatModes, CanBlockIfShadowUnknownParamStaysManual)
{
    expectManual(QStringLiteral(
        "Mode$ CanBlockIfShadow | ValidAttacker$ Creature.withShadow | ValidBlocker$ Card.Self | Bogus$ 1"));
}

// CantAttack forms.
TEST(T5StaticCombatModes, CantAttackSelfIsAutomated)
{
    expectSupported(QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self"));
}

// Giant Turtle / Halls of Mist: "attacked during its controller's last turn" is read from the turn history's
// per-controller record of last turn's attackers (TurnHistory::attackersLastTurnByController; automated by #2042).
TEST(T5StaticCombatModes, CantAttackAttackedLastTurnIsRead)
{
    expectSupported(QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self+attackedLastTurn"));
}

// Medomai the Ageless: the board the condition is measured on has no "this turn is an extra turn" fact.
TEST(T5StaticCombatModes, CantAttackExtraTurnConditionStaysManual)
{
    expectManual(QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self | Condition$ SolidTurn"));
}

// CantBlockBy forms.
TEST(T5StaticCombatModes, CantBlockByIsAutomated)
{
    expectSupported(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self+attacking | ValidBlocker$ Creature"));
}

TEST(T5StaticCombatModes, CantBlockByCommittedCrimeCount)
{
    expectSupported(
        QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | CheckSVar$ Count$CommittedCrimeThisTurn.1.0"));
}

TEST(T5StaticCombatModes, CantBlockByNoAbilitiesPair)
{
    expectSupported(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Creature.NoAbilities+YouCtrl | ValidBlocker$ "
                                   "Creature.!NoAbilities"));
}

// `Count$YouRollThisTurn` is not a count the rules read.
TEST(T5StaticCombatModes, CantBlockByUnreadCountStaysManual)
{
    expectManual(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | CheckSVar$ X | SVarCompare$ LT3"),
                 QStringLiteral("SVar:X:Count$YouRollThisTurn\n"));
}

// `Count$YouScryThisTurn` is read from the turn history.
TEST(T5StaticCombatModes, CantBlockByScriedThisTurnIsRead)
{
    expectSupported(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | CheckSVar$ X | SVarCompare$ LT3"),
                    QStringLiteral("SVar:X:Count$YouScryThisTurn\n"));
}

// Hooded Horror: the most creatures any one player controls is a board property, read since t8-004.
TEST(T5StaticCombatModes, CantBlockByMostCreatures)
{
    expectSupported(
        QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self+attacking | CheckSVar$ X | SVarCompare$ EQY"),
        QStringLiteral("SVar:X:Count$Valid Creature.DefenderCtrl\nSVar:Y:PlayerCountPlayers$HighestValid "
                       "Creature.YouCtrl\n"));
}

// MustAttack forms.
TEST(T5StaticCombatModes, MustAttackSelfIsAutomated)
{
    expectSupported(QStringLiteral("Mode$ MustAttack | ValidCreature$ Card.Self"));
}

TEST(T5StaticCombatModes, MustAttackEnchantedPlayersCreatures)
{
    expectSupported(QStringLiteral("Mode$ MustAttack | ValidCreature$ Creature.EnchantedPlayerCtrl"));
}

TEST(T5StaticCombatModes, MustAttackUnlessPresent)
{
    expectSupported(QStringLiteral(
        "Mode$ MustAttack | ValidCreature$ Card.Self | IsPresent$ Card.namedAdvocate of the Beast+YouCtrl "
        "| PresentCompare$ EQ0"));
}

// Galactus: `MustAttack$ Opponent.lifeEQX` names the opponent with the most life, a defender the server can't pick.
TEST(T5StaticCombatModes, MustAttackOpponentWithMostLifeStaysManual)
{
    expectManual(QStringLiteral("Mode$ MustAttack | ValidCreature$ Card.Self | MustAttack$ Opponent.lifeEQX"),
                 QStringLiteral("SVar:X:Count$OppGreatestLifeTotal\n"));
}

// Cogwork Tracker: `ValidPlayer$ Opponent.NotedDefender` needs the player noted for cards of that name.
TEST(T5StaticCombatModes, MustAttackNotedDefenderStaysManual)
{
    expectManual(QStringLiteral("Mode$ MustAttack | ValidPlayer$ Opponent.NotedDefender | ValidCreature$ Card.Self"));
}

// AttackRequirement (Ekundu Cyclops, Magnetic Web, Viashino Bey): "if a <ValidCard> creature attacks, each
// <ValidAttacker> creature attacks if able"; the server reports the missing attacker when attackers are declared.
TEST(T5StaticCombatModes, AttackRequirementSelf)
{
    expectSupported(QStringLiteral("Mode$ AttackRequirement | ValidCard$ Card.Self | ValidAttacker$ Creature.YouCtrl"));
}

TEST(T5StaticCombatModes, AttackRequirementSharedCounterGate)
{
    expectSupported(QStringLiteral("Mode$ AttackRequirement | ValidCard$ Card.counters_GE1_MAGNET | ValidAttacker$ "
                                   "Card.counters_GE1_MAGNET"));
}

TEST(T5StaticCombatModes, AttackRequirementUnreadSelectorStaysManual)
{
    expectManual(QStringLiteral("Mode$ AttackRequirement | ValidCard$ Card.Self | ValidAttacker$ "
                                "Creature.BogusProperty"));
}

// CanAttackIfHaste (Frenzied Saddlebrute, Instill Energy): the sickness advisory reads it per defender.
TEST(T5StaticCombatModes, CanAttackIfHasteIsRead)
{
    expectSupported(QStringLiteral("Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl"));
    expectSupported(QStringLiteral("Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy"));
}

// Any other target filter, or a selector property the server can't judge, keeps the line manual.
TEST(T5StaticCombatModes, CanAttackIfHasteUnreadFiltersStayManual)
{
    expectManual(QStringLiteral("Mode$ CanAttackIfHaste | ValidTarget$ Opponent"));
    expectManual(QStringLiteral("Mode$ CanAttackIfHaste | ValidCard$ Creature.BogusProperty"));
}
