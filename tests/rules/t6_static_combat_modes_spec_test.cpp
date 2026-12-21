// t6-static-combat-modes: the printed combat statics the second pass of Plan 6 wave 1 still refused. Scripts are
// made-up cards in Forge syntax, copied from the real card lines named in each test.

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

// NoCleanupDamage (Ancient Adamantoise, Patient Zero, Uthgardt Fury): "damage isn't removed from <ValidCard>
// during cleanup steps". Marked damage is only cleared when the card changes zone, so the mode already holds.
TEST(T6StaticCombatModes, NoCleanupDamageSelf)
{
    expectSupported(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Card.Self"));
}

TEST(T6StaticCombatModes, NoCleanupDamageAllCreatures)
{
    expectSupported(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Creature"));
}

TEST(T6StaticCombatModes, NoCleanupDamageOpponentCreatures)
{
    expectSupported(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Creature.OppCtrl"));
}

TEST(T6StaticCombatModes, NoCleanupDamageWhileOnBattlefield)
{
    expectSupported(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Card.Self+inZoneBattlefield"));
}

TEST(T6StaticCombatModes, NoCleanupDamageCommandZoneSource)
{
    expectSupported(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Card.Self | EffectZone$ Command"));
}

// A selector property the server can't judge keeps the line manual.
TEST(T6StaticCombatModes, NoCleanupDamageUnreadSelectorStaysManual)
{
    expectManual(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Creature.BogusProperty"));
}

TEST(T6StaticCombatModes, NoCleanupDamageUnknownParamStaysManual)
{
    expectManual(QStringLiteral("Mode$ NoCleanupDamage | ValidCard$ Card.Self | Bogus$ 1"));
}

// CanAttackIfHaste (Frenzied Saddlebrute, Instill Energy): the attack is already player-driven, but the client is
// told about summoning sickness through one haste attribute, which the server doesn't report for this mode yet.
TEST(T6StaticCombatModes, CanAttackIfHasteStaysManual)
{
    expectManual(QStringLiteral("Mode$ CanAttackIfHaste | ValidCard$ Card.Self+!ThisTurnEntered"));
    expectManual(QStringLiteral("Mode$ CanAttackIfHaste | ValidCard$ Creature.EnchantedBy"));
}

// Chaos Lord: "all creatures can attack your opponents ... as though those creatures had haste" - the client's
// single haste attribute can't say "only against these defenders".
TEST(T6StaticCombatModes, CanAttackIfHasteValidTargetStaysManual)
{
    expectManual(QStringLiteral("Mode$ CanAttackIfHaste | ValidTarget$ Opponent,Planeswalker.OppCtrl"));
}

// Angelic Arbiter: "each opponent who cast a spell this turn can't attack with creatures" - the selector property
// `castSpellThisTurn` is not one the server judges on a player.
TEST(T6StaticCombatModes, CantAttackOpponentWhoCastSpellStaysManual)
{
    expectManual(QStringLiteral("Mode$ CantAttack | ValidCard$ Creature.ControlledBy Opponent.castSpellThisTurn"));
}

// Pramikon, Sky Rampart / Mystic Barrier: only the nearest opponent in the chosen direction may be attacked; the
// direction chosen by an earlier effect isn't stored for the static to read.
TEST(T6StaticCombatModes, CantAttackNotNearestInChosenDirectionStaysManual)
{
    expectManual(QStringLiteral("Mode$ CantAttack | DefenderNotNearestToYouInChosenDirection$ True"));
}

// Medomai the Ageless: the board the condition is measured on has no "this turn is an extra turn" fact.
TEST(T6StaticCombatModes, CantAttackExtraTurnConditionStaysManual)
{
    expectManual(QStringLiteral("Mode$ CantAttack | ValidCard$ Card.Self | Condition$ ExtraTurn"));
}

// Hooded Horror: the defender's creature count against the most creatures any one player controls, both
// counts the rules read.
TEST(T6StaticCombatModes, CantBlockByMostCreaturesIsAutomated)
{
    expectSupported(
        QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self+attacking | CheckSVar$ X | SVarCompare$ EQY"),
        QStringLiteral("SVar:X:Count$Valid Creature.DefenderCtrl\nSVar:Y:PlayerCountPlayers$HighestValid "
                       "Creature.YouCtrl\n"));
}

// Nightkin Ambusher: `ValidDefender$ Player.Condition Counters.RAD` names the defending player's rad counters, a
// player condition the selector doesn't read.
TEST(T6StaticCombatModes, CantBlockByDefenderWithRadCounterStaysManual)
{
    expectManual(
        QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | ValidDefender$ Player.Condition Counters.RAD"));
}

// Graxiplon: the most prominent creature type among the defender's creatures is a count the rules read.
TEST(T6StaticCombatModes, CantBlockByMostProminentCreatureType)
{
    expectSupported(QStringLiteral("Mode$ CantBlockBy | ValidAttacker$ Card.Self | CheckSVar$ X | SVarCompare$ LT3"),
                    QStringLiteral("SVar:X:Count$MostProminentCreatureType Creature.DefenderCtrl\n"));
}
