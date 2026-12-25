// T5a gate activation restrictions: an activation key (PlayerTurn, OpponentTurn, ActivationZone, Activator,
// ActivationLimit, SorcerySpeed, GameActivationLimit, Activation, ActivationPhases) describes how an ability
// is activated, never what an effect does. An activated ability's family check defers to the activation gate
// that the server runs; a link that is never activated or cast ignores the key. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &lines)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Artifact\n") + lines);
    return checkSupport(script.faces.first());
}

bool abilitySupported(const QString &line, QString *why = nullptr)
{
    const FaceSupport support = supportOf(line + QLatin1Char('\n'));
    if (support.abilities.isEmpty()) {
        if (why) {
            *why = QStringLiteral("no ability");
        }
        return false;
    }
    if (why) {
        *why = support.abilities.first().reasons.join(QStringLiteral(", "));
    }
    return support.abilities.first().supported;
}

void expectSupported(const char *line)
{
    QString why;
    EXPECT_TRUE(abilitySupported(QString::fromUtf8(line), &why)) << line << ": " << why.toStdString();
}

void expectManual(const char *line)
{
    QString why;
    EXPECT_FALSE(abilitySupported(QString::fromUtf8(line), &why)) << line;
}
} // namespace

TEST(T5GateActivationRestrictionsB, ActivatedFamilyParamsDeferToTheActivationGate)
{
    // Each key is read by the activation command for a printed activated ability, whatever the API's family
    // check says. The APIs here are registered families (and Token, which has its own parameter reader).
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | PlayerTurn$ True");
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | OpponentTurn$ True");
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | Activator$ Player");
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | ActivationZone$ Graveyard");
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | "
                    "ActivationPhases$ Declare Blockers->EndCombat | ActivationAfterBlockers$ True");
    expectSupported("A:AB$ CopySpellAbility | Cost$ 1 | TargetType$ Spell | ValidTgts$ Instant | "
                    "ActivationZone$ Graveyard");
    expectSupported("A:AB$ RepeatEach | Cost$ 1 | RepeatPlayers$ Player | RepeatSubAbility$ DBGain | "
                    "ActivationZone$ Command\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1");
    expectSupported("A:AB$ Branch | Cost$ 1 | BranchConditionSVar$ X | TrueSubAbility$ DBGain | PlayerTurn$ True\n"
                    "SVar:X:Count$Valid Creature.YouCtrl\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1");
    expectSupported("A:AB$ RollDice | Cost$ 1 | Sides$ 6 | ActivationZone$ Graveyard");
    expectSupported("A:AB$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "ActivationZone$ Graveyard | PlayerTurn$ True");
    expectSupported("A:AB$ Token | Cost$ 1 | TokenScript$ g_1_1_saproling | Activator$ Player");
    expectSupported("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | ActivationLimit$ 1");
    expectSupported("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | Activator$ Player.Owner");
}

TEST(T5GateActivationRestrictionsB, UnreadableActivationValuesStayManual)
{
    // A gate the server cannot parse or measure, an unreadable activator, a limit that counts a target and a bad
    // phase list.
    expectManual("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | PlayerTurn$ Maybe");
    expectManual("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | Activator$ Player.Nobody");
    expectManual("A:AB$ Branch | Cost$ 1 | BranchConditionSVar$ X | TrueSubAbility$ DBGain | ActivationLimit$ Y\n"
                 "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Count$TargetPower\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 1");
    expectManual("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ False");
    expectManual("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | OpponentTurn$ True");
    expectManual("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | GameActivationLimit$ 2");
    expectManual("A:AB$ Animate | Cost$ 1 | Defined$ Self | Keywords$ Haste | ActivationPhases$ Sometime");
}

TEST(T5GateActivationRestrictionsB, ManaAbilitiesKeepLimitsTheManaPathCannotEnforce)
{
    // Tapping for mana does not read who may activate or the activation zone (MANA-ACTIVATION-GATES).
    expectManual("A:AB$ Mana | Cost$ T | Produced$ R | Activator$ Player");
    expectManual("A:AB$ Mana | Cost$ T | Produced$ R | ActivationZone$ Hand");
    // A timing value it can't read stays manual too.
    expectManual("A:AB$ Mana | Cost$ T | Produced$ R | SorcerySpeed$ Maybe");
    expectManual("A:AB$ Mana | Cost$ T | Produced$ R | ActivationPhases$ Sometime");
    // Sorcery speed, phases and a limit beside a turn gate are enforced at the tap since #3005.
    expectSupported("A:AB$ Mana | Cost$ T | Produced$ R | SorcerySpeed$ True");
    expectSupported("A:AB$ Mana | Cost$ T | Produced$ R | ActivationPhases$ Upkeep");
    expectSupported("A:AB$ Mana | Cost$ T | Produced$ R | PlayerTurn$ True | ActivationLimit$ 1");
    // The turn gate alone is read as the mana ability's condition.
    expectSupported("A:AB$ Mana | Cost$ T | Produced$ R | PlayerTurn$ True");
}

TEST(T5GateActivationRestrictionsB, SpellTurnGateIsNotAnEffectRestriction)
{
    // A spell is cast, not activated. The turn word is a cast-timing rule, not something the effect does;
    // t6-gate-activation-restrictions-b stops treating it as a blocker (the cast phase check still runs).
    expectSupported("A:SP$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True");
    expectSupported("A:SP$ Draw | Cost$ 1 | NumCards$ 1 | OpponentTurn$ True");
}

TEST(T5GateActivationRestrictionsB, SpellPhasesAreReadWhereTheyAreEnforced)
{
    // ActivationPhases$ (with ActivationFirstCombat$) is judged when the spell is cast (castTimingRefusal).
    expectSupported("A:SP$ FlipCoin | WinSubAbility$ DBGain | LoseSubAbility$ DBLose | "
                    "ActivationPhases$ Declare Blockers->EndCombat\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1");
    // ActivationAfterBlockers$ True is judged at cast time too (a combat with attackers, declare blockers to end of
    // combat), with or without a phase list (#1910).
    expectSupported("A:SP$ FlipCoin | WinSubAbility$ DBGain | LoseSubAbility$ DBLose | "
                    "ActivationPhases$ Declare Blockers->EndCombat | ActivationAfterBlockers$ True\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1");
    expectSupported("A:SP$ FlipCoin | WinSubAbility$ DBGain | LoseSubAbility$ DBLose | ActivationAfterBlockers$ True\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1");
    // A value other than True is not read.
    expectManual("A:SP$ FlipCoin | WinSubAbility$ DBGain | LoseSubAbility$ DBLose | ActivationAfterBlockers$ Maybe\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1");
    // A spell's ActivationZone$ / Activator$ / ActivationLimit$ / SorcerySpeed$ is not read at cast time: kept manual.
    expectManual("A:SP$ Draw | NumCards$ 1 | ActivationLimit$ 1");
    expectManual("A:SP$ Draw | NumCards$ 1 | SorcerySpeed$ True");
    expectManual("A:SP$ FlipCoin | WinSubAbility$ DBGain | LoseSubAbility$ DBLose | ActivationPhases$ Sometime\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ Draw | NumCards$ 1");
}

TEST(T5GateActivationRestrictionsB, GateWithACountedConditionIsJudgedAsAWhole)
{
    // PlayerTurn$ beside a CheckSVar$ gate: the whole gate must parse and measure.
    expectSupported("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | CheckSVar$ X | SVarCompare$ GE3\n"
                    "SVar:X:Count$Valid Creature.YouCtrl");
    expectManual("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | CheckSVar$ X | SVarCompare$ GE3\n"
                 "SVar:X:Count$NoSuchThing");
    // ConditionCheckSVar$ is the resolver's gate, not the activation's: the turn gate is read on its own
    // (t6-gate-activation-restrictions-b) and the resolver measures the condition when the link resolves.
    expectSupported("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | ConditionCheckSVar$ X | "
                    "ConditionSVarCompare$ GE3\nSVar:X:Count$Valid Creature.YouCtrl");
}

TEST(T5GateActivationRestrictionsB, ChainedLinksIgnoreActivationKeys)
{
    // A sub-ability of a chain is neither activated nor cast, so an activation key on it means nothing.
    expectSupported("A:SP$ Draw | Cost$ 1 | NumCards$ 1 | SubAbility$ DBToken\n"
                    "SVar:DBToken:DB$ Token | TokenScript$ g_1_1_saproling | ActivationPhases$ Upkeep");
    expectSupported("A:SP$ Draw | Cost$ 1 | NumCards$ 1 | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 1 | PlayerTurn$ True | ActivationLimit$ 1");
}
