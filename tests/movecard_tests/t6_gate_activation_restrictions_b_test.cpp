/** @file t6_gate_activation_restrictions_b_test.cpp
 *  @brief T6 gate activation restrictions B: a key that only shapes how an ability is activated (PlayerTurn,
 *         OpponentTurn, ActivationZone, Activator, ActivationLimit, SorcerySpeed, GameActivationLimit,
 *         Activation, Activate) never blocks a link that is not an activated ability, nor a registered
 *         family's activated ability whose value the engine interprets. A value it cannot interpret stays
 *         manual, and ValidAfterStack$ is judged by the shared target reader beside ValidTgts$.
 *         Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{
rules::FaceSupport supportOf(const QString &lines)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Sample\nManaCost:1\nTypes:Artifact\n") + lines);
    return rules::checkSupport(script.faces.first());
}

/// The reasons of the first ability (empty when it is supported).
QStringList reasonsOf(const QString &lines)
{
    const rules::FaceSupport support = supportOf(lines);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("no ability")} : support.abilities.first().reasons;
}

bool hasReason(const QStringList &reasons, const QString &wanted)
{
    for (const QString &reason : reasons) {
        if (reason == wanted || reason.startsWith(wanted + QLatin1Char(':'))) {
            return true;
        }
    }
    return false;
}

void expectSupported(const char *line)
{
    const QStringList reasons = reasonsOf(QString::fromUtf8(line));
    EXPECT_TRUE(reasons.isEmpty()) << line << ": " << reasons.join(QStringLiteral(", ")).toStdString();
}

void expectReason(const char *line, const char *reason)
{
    const QStringList reasons = reasonsOf(QString::fromUtf8(line));
    EXPECT_TRUE(hasReason(reasons, QString::fromLatin1(reason)))
        << line << ": " << reasons.join(QStringLiteral(", ")).toStdString();
}
} // namespace

TEST(T6GateActivationRestrictionsB, SpellTurnWordsAreCastTimingNotEffectRestrictions)
{
    // A spell is cast, not activated: its turn word says when it may be cast and changes nothing about
    // what it does, so it does not block the effect.
    expectSupported("A:SP$ Draw | NumCards$ 1 | PlayerTurn$ True");
    expectSupported("A:SP$ Draw | NumCards$ 1 | OpponentTurn$ True");
    expectSupported("A:SP$ Tap | ValidTgts$ Creature | OpponentTurn$ True");
    expectSupported("A:SP$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Hand | OpponentTurn$ True");
    expectSupported("A:SP$ AddTurn | NumTurns$ 1 | PlayerTurn$ True");
    expectSupported("A:SP$ Charm | Choices$ DBGain | PlayerTurn$ True\nSVar:DBGain:DB$ GainLife | LifeAmount$ 1");
}

TEST(T6GateActivationRestrictionsB, SpellKeepsTheKeysThatShapeAnActivationItDoesNotHave)
{
    // These shape an activation a cast does not have; with no value to read they stay manual (t5a).
    expectReason("A:SP$ Draw | NumCards$ 1 | ActivationLimit$ 1", "param:Draw.ActivationLimit");
    expectReason("A:SP$ Draw | NumCards$ 1 | SorcerySpeed$ True", "param:Draw.SorcerySpeed");
}

TEST(T6GateActivationRestrictionsB, ChainedLinksIgnoreActivationOnlyKeys)
{
    // A sub-ability is never activated, so an activation key on it says nothing about the effect.
    expectSupported("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 1 | PlayerTurn$ True");
    // #2464: AlterAttribute's `Activate$` is not an activation key: it is the effect (False un-suspects), which the
    // handler now runs, so the chain is supported.
    EXPECT_TRUE(reasonsOf("A:SP$ Draw | NumCards$ 1 | SubAbility$ DBAlter\n"
                          "SVar:DBAlter:DB$ AlterAttribute | Defined$ Self | Attributes$ Suspected | Activate$ False")
                    .isEmpty());
}

TEST(T6GateActivationRestrictionsB, RegisteredFamiliesAcceptInterpretedActivationKeys)
{
    // The activation keys are enforced (where the server can) when the ability is activated; they never
    // describe the effect, so a registered family's ability is not blocked by a value the engine reads.
    expectSupported("A:AB$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "ActivationZone$ Graveyard | ActivationPhases$ Upkeep | PlayerTurn$ True");
    expectSupported("A:AB$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield | "
                    "ActivationZone$ Graveyard | PlayerTurn$ True | Activation$ Metalcraft");
    expectSupported("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | ActivationLimit$ 1");
    expectSupported("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | SorcerySpeed$ True");
    expectSupported("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | ConditionCheckSVar$ X | "
                    "ConditionSVarCompare$ GE3\nSVar:X:Count$Valid Creature.YouCtrl");
}

TEST(T6GateActivationRestrictionsB, UninterpretedActivationValuesStayManual)
{
    expectReason("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ Maybe", "param:Draw.PlayerTurn");
    expectReason("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | PlayerTurn$ True | OpponentTurn$ True", "param:Draw.PlayerTurn");
    expectReason("A:AB$ Draw | Cost$ 1 | NumCards$ 1 | GameActivationLimit$ 2", "param:Draw.GameActivationLimit");
    // A count the activation gate can work out is enforced per turn like a number (t8-096).
    expectSupported("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | ActivationLimit$ X\n"
                    "SVar:X:Count$Valid Creature.YouCtrl");
    expectReason("A:AB$ DamageAll | Cost$ B | NumDmg$ 1 | ValidCards$ Creature | ActivationLimit$ X",
                 "param:DamageAll.ActivationLimit");
    // Player.EnchantedController is the host's controller (t8-370); Player.Owner is the owner (t8-372).
    expectSupported("A:AB$ RemoveCounter | Cost$ 1 | CounterType$ P1P1 | CounterNum$ 1 | "
                    "Activator$ Player.EnchantedController");
    expectSupported("A:AB$ RemoveCounter | Cost$ 1 | CounterType$ P1P1 | CounterNum$ 1 | Activator$ Player.Owner");
    expectReason("A:AB$ RemoveCounter | Cost$ 1 | CounterType$ P1P1 | CounterNum$ 1 | Activator$ Player.Nobody",
                 "param:RemoveCounter.Activator");
    // A Case's solved designation is read (#2684); a word nothing reads is not.
    expectSupported("A:AB$ ChangeZone | Cost$ 1 | Defined$ Self | Origin$ Battlefield | Destination$ Hand | "
                    "Activation$ Solved");
    expectReason("A:AB$ Animate | Cost$ 1 | Defined$ Self | Activation$ NoSuchWord", "param:Animate.Activation");
}

TEST(T6GateActivationRestrictionsB, ValidAfterStackIsAStackTimeTargetRestriction)
{
    // ValidAfterStack$ narrows the targets by a property they had as the ability was activated. The shared target
    // reader judges `Ability.IsTargeting <player selector>` beside ValidTgts$ (t8-159).
    expectSupported("A:AB$ DealDamage | Cost$ 1 | ValidTgts$ Opponent | "
                    "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife | NumDmg$ 2");
    expectSupported("A:AB$ TargetOnly | Cost$ 1 | ValidTgts$ Opponent | "
                    "ValidAfterStack$ Ability.IsTargeting Player.hasMoreLife");
    // A count whose amount the face does not define stays manual.
    expectReason("A:AB$ Draw | Cost$ 1 | ValidTgts$ Opponent | "
                 "ValidAfterStack$ Ability.IsTargeting Player.HasCardsInHand_Card_GEY | Defined$ You | NumCards$ 1",
                 "param:Draw.ValidAfterStack");
}
