// t8-356 (part 1 of 4): Continuous static keys. `Phases$` is a static gate: the static applies only while the
// game is in one of the named phases (Zurgo, Thunder's Decree). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/ability_grant.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{
StaticCondition conditionOf(const char *line)
{
    return StaticCondition::parse(ScriptAbility::parse(QString::fromUtf8(line)));
}

QStringList reasonsOf(const QString &body)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Warrior\nPT:1/1\n") + body);
    return checkSupport(script.faces.value(0)).vetoReasons;
}
} // namespace

TEST(T8_356_ContinuousStaticKeys, PhasesGateHoldsOnlyInItsPhases)
{
    const StaticCondition c =
        conditionOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Phases$ End of Turn");
    ASSERT_TRUE(c.isSupported());
    EXPECT_TRUE(c.conditional);
    EXPECT_EQ(c.phases, QStringList{"End of Turn"});

    BoardView board;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown) << "no phase known";

    board.currentPhase = 10; // End/Cleanup
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);

    board.currentPhase = 3; // First Main
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
}

TEST(T8_356_ContinuousStaticKeys, PhasesGateReadsACommaList)
{
    const StaticCondition c =
        conditionOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Phases$ Upkeep,Main1");
    ASSERT_TRUE(c.isSupported());
    EXPECT_EQ(c.phases, (QStringList{"Upkeep", "Main1"}));

    BoardView board;
    board.currentPhase = 1;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.currentPhase = 3;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.currentPhase = 5;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No);
}

TEST(T8_356_ContinuousStaticKeys, UnknownPhaseWordKeepsTheLineManual)
{
    const StaticCondition c =
        conditionOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Phases$ Bogus");
    EXPECT_FALSE(c.isSupported());
    EXPECT_TRUE(c.reasons.contains(QStringLiteral("phase:Bogus"))) << c.reasons.join(';').toStdString();
}

TEST(T8_356_ContinuousStaticKeys, PhasesCombinesWithTheOtherConditions)
{
    const StaticCondition c = conditionOf(
        "Mode$ Continuous | Affected$ Warrior.YouCtrl | AddPower$ 1 | Condition$ PlayerTurn | Phases$ End of Turn");
    ASSERT_TRUE(c.isSupported());
    BoardView board;
    board.currentPhase = 10;
    board.yourTurn = true;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Yes);
    board.yourTurn = false;
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::No) << "the named condition still ANDs";
    board.yourTurn.reset();
    EXPECT_EQ(c.evaluate(c.measure(board, {})), Match::Unknown);
}

TEST(T8_356_ContinuousStaticKeys, GainsAbilitiesLimitPerTurnIsRead)
{
    // Mairsil, the Pretender: each gained ability may be activated once each turn.
    const QString line =
        QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                       "GainsAbilitiesOf$ Card.YouOwn+counters_GE1_CAGE | GainsAbilitiesOfZones$ Exile | "
                       "GainsAbilitiesLimitPerTurn$ 1\n");
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:Test\nManaCost:2\nTypes:Creature Wizard\nPT:1/1\n") + line);
    const CardFace &face = script.faces.value(0);
    const GainedAbilities gains = GainedAbilities::parse(face.statics.value(0), face);
    EXPECT_EQ(gains.limitPerTurn, 1);
    EXPECT_TRUE(gains.unsupported.isEmpty()) << gains.unsupported.join(',').toStdString();
    EXPECT_TRUE(checkSupport(face).vetoReasons.isEmpty()) << checkSupport(face).vetoReasons.join(';').toStdString();
}

TEST(T8_356_ContinuousStaticKeys, UnreadableGainsAbilitiesLimitStaysManual)
{
    const QStringList reasons =
        reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | "
                                 "GainsAbilitiesOf$ Creature | GainsAbilitiesLimitPerTurn$ X\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Continuous.GainsAbilitiesLimitPerTurn")))
        << reasons.join(';').toStdString();
}

TEST(T8_356_ContinuousStaticKeys, GrantedActivationLimitTakesTheTighterCap)
{
    EXPECT_EQ(grantedActivationLimit(0, 0), 0) << "no limit on either side";
    EXPECT_EQ(grantedActivationLimit(1, 0), 1) << "only the granted line caps it";
    EXPECT_EQ(grantedActivationLimit(0, 2), 2) << "only the granting static caps it";
    EXPECT_EQ(grantedActivationLimit(1, 2), 1) << "the granted line's cap is tighter";
    EXPECT_EQ(grantedActivationLimit(2, 1), 1) << "the granting static's cap is tighter";
    EXPECT_EQ(grantedActivationLimit(2, 2), 2);
}

TEST(T8_356_ContinuousStaticKeys, ContinuousLineWithPhasesDropsThePhasesReason)
{
    // Only the Phases reason is gone: the granted CantSacrifice static and the grant itself have their own readers.
    const QStringList reasons =
        reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Warrior.YouCtrl+token | AddStaticAbility$ NoSacEOT | "
                                 "Condition$ PlayerTurn | Phases$ End of Turn\n"
                                 "SVar:NoSacEOT:Mode$ CantSacrifice | ValidCard$ Card.Self | "
                                 "Description$ This token can't be sacrificed at end of turn.\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.Phases"))) << reasons.join(';').toStdString();
}

TEST(T8_356_ContinuousStaticKeys, PhasesStaysWithTheCastRestriction)
{
    // CastRestrictionStatic reads `Phases$ BeginCombat->EndCombat` itself as the combat window; the static gate
    // must not judge the same key on its lines.
    const CastRestrictionStatic combat = CastRestrictionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ CantBeActivated | ValidCard$ Card | Phases$ BeginCombat->EndCombat")));
    EXPECT_TRUE(combat.combatOnly);
    EXPECT_TRUE(combat.isSupported()) << combat.reasons.join(';').toStdString();
    // A Continuous line reads the same range as the phase gate.
    const StaticCondition continuous =
        conditionOf("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Phases$ BeginCombat->EndCombat");
    ASSERT_TRUE(continuous.isSupported());
    BoardView board;
    board.currentPhase = 7; // Combat Damage
    EXPECT_EQ(continuous.evaluate(continuous.measure(board, {})), Match::Yes);
    board.currentPhase = 3; // First Main, outside the window
    EXPECT_EQ(continuous.evaluate(continuous.measure(board, {})), Match::No);
}

TEST(T8_356_ContinuousStaticKeys, PhasesOnACantAttackLineStaysManual)
{
    // Only Continuous lines read Phases$; elsewhere it must not be dropped and leave the static always on.
    const QString line = QStringLiteral("S:Mode$ CantAttack | ValidCard$ Card.Self");
    EXPECT_TRUE(reasonsOf(line + "\n").isEmpty()) << reasonsOf(line + "\n").join(';').toStdString();
    EXPECT_FALSE(reasonsOf(line + " | Phases$ Upkeep\n").isEmpty());
}

TEST(T8_356_ContinuousStaticKeys, PhasesOnAnUntapOtherLineStaysManual)
{
    const QString line =
        QStringLiteral("S:Mode$ UntapOtherPlayer | ValidCard$ Creature.YouCtrl | ValidPlayer$ Opponent");
    EXPECT_TRUE(reasonsOf(line + "\n").isEmpty()) << reasonsOf(line + "\n").join(';').toStdString();
    EXPECT_FALSE(reasonsOf(line + " | Phases$ Upkeep\n").isEmpty());
}

TEST(T8_356_ContinuousStaticKeys, ContinuousPowerLineWithPhasesIsAccepted)
{
    const QStringList reasons = reasonsOf(
        QStringLiteral("S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | Phases$ Upkeep\n"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(';').toStdString();
}

TEST(T8_356_ContinuousStaticKeys, PhasesOnAnAttackRequirementStaysManual)
{
    const QString line = QStringLiteral("Mode$ AttackRequirement | ValidCard$ Creature | ValidAttacker$ Creature");
    EXPECT_TRUE(AttackRequirement::parse(ScriptAbility::parse(line)).isSupported());
    EXPECT_FALSE(AttackRequirement::parse(ScriptAbility::parse(line + " | Phases$ Upkeep")).isSupported());
}
