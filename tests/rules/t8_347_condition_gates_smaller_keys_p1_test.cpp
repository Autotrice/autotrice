/** @file t8_347_condition_gates_smaller_keys_p1_test.cpp
 *  @brief T8-347 condition gates, smaller keys (part 1 of 4): the shared condition keys read registry-wide instead of
 *         per effect. `ConditionZone$` on an untap of the remembered cards, `IsPresent$` selector forms on an
 *         activation, `Activation$ Solved`, `ConditionPlayerDefined$ Remembered` and `ConditionChosenColor$`.
 *         Made-up cards and SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/static_condition.h>

using namespace rules;

namespace
{

QStringList linkReasons(const QString &line, const QMap<QString, QString> &svars = {})
{
    return checkAbilityLink(ScriptAbility::parse(line), false, svars.isEmpty() ? nullptr : &svars);
}

/// The reasons of the first ability line of a made-up card.
QStringList faceAbilityReasons(const QString &card)
{
    const CardScript script = CardScript::parse(card);
    EXPECT_EQ(script.faces.size(), 1);
    const FaceSupport support = checkSupport(script.faces.first());
    EXPECT_FALSE(support.abilities.isEmpty());
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

} // namespace

// UNTAP-CONDITION-ZONE: the untap of the remembered cards counts the zone ConditionZone$ names (spell mastery:
// "if there are two or more instant and/or sorcery cards in your graveyard, untap those lands").
TEST(ConditionGatesSmallerKeys, UntapRememberedReadsConditionZone)
{
    const QString line = QStringLiteral("DB$ Untap | Defined$ Remembered | ConditionPresent$ "
                                        "Instant.YouOwn,Sorcery.YouOwn | ConditionZone$ Graveyard | "
                                        "ConditionCompare$ GE2");
    const LinkCondition condition = LinkCondition::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(condition.isSupported()) << joined(condition.reasons).toStdString();
    EXPECT_EQ(condition.zone, QStringLiteral("Graveyard"));
    EXPECT_TRUE(linkReasons(line).isEmpty()) << joined(linkReasons(line)).toStdString();
}

TEST(ConditionGatesSmallerKeys, UntapRememberedRefusesAnUnknownConditionZone)
{
    const QString line = QStringLiteral("DB$ Untap | Defined$ Remembered | ConditionPresent$ Instant.YouOwn | "
                                        "ConditionZone$ Command");
    const QStringList reasons = linkReasons(line);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Untap.ConditionZone"))) << joined(reasons).toStdString();
}

// TOKEN-ISPRESENT: an activation gate's selector still has to be one the shared reader understands.
TEST(ConditionGatesSmallerKeys, TokenActivationIsPresentStillRefusesAnUnknownProperty)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("AB$ Token | TokenScript$ c_a_treasure_sac | IsPresent$ Creature.YouCtrl+NoSuchThing"));
    EXPECT_FALSE(reasons.isEmpty());
}

// ACTIVATION-WORD: `Activation$ Solved` is the Case's solved designation, read like `Condition$`.
TEST(ConditionGatesSmallerKeys, PutCounterActivationSolvedIsSupported)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("AB$ PutCounter | Cost$ 2 U | ValidTgts$ Artifact.nonCreature | Activation$ Solved | "
                       "CounterType$ P1P1 | CounterNum$ 4"));
    const StaticCondition gate = StaticCondition::parseParams(line);
    EXPECT_TRUE(gate.conditional);
    EXPECT_TRUE(gate.isSupported()) << joined(gate.reasons).toStdString();
    EXPECT_TRUE(gate.hasPresence);
    const QStringList reasons = faceAbilityReasons(
        QStringLiteral("Name:Test Case\nManaCost:U\nTypes:Enchantment Case\n"
                       "A:AB$ PutCounter | Cost$ 2 U | ValidTgts$ Artifact.nonCreature | Activation$ Solved | "
                       "CounterType$ P1P1 | CounterNum$ 4\nOracle:x\n"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(ConditionGatesSmallerKeys, PutCounterActivationUnknownWordStaysManual)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("AB$ PutCounter | ValidTgts$ Artifact | Activation$ NoSuchWord | CounterType$ P1P1 | "
                       "CounterNum$ 1"));
    EXPECT_FALSE(StaticCondition::parseParams(line).isSupported());
}

// CONDITION-PLAYER-DEFINED: the remembered player a damage link saw is a player form the gate can resolve.
TEST(ConditionGatesSmallerKeys, TapConditionPlayerDefinedRemembered)
{
    const QString line = QStringLiteral("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ Remembered | "
                                        "ConditionPlayerContains$ You");
    const QStringList reasons = linkReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(ConditionGatesSmallerKeys, PutCounterConditionPlayerDefinedRemembered)
{
    const QString line = QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | "
                                        "ConditionPlayerDefined$ Remembered | ConditionPlayerContains$ You");
    const QStringList reasons = linkReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(ConditionGatesSmallerKeys, ConditionPlayerDefinedStillRefusesAnUnknownForm)
{
    const QStringList reasons = linkReasons(QStringLiteral("DB$ Tap | Defined$ Self | ConditionPlayerDefined$ "
                                                           "NoSuchPlayer | ConditionPlayerContains$ You"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Tap.ConditionPlayerDefined"))) << joined(reasons).toStdString();
}

// TOKEN-CHOSEN-COLOR: the token link of a permanent that chose a colour as it entered runs only for that colour.
TEST(ConditionGatesSmallerKeys, TokenConditionChosenColorIsAGate)
{
    const QString line =
        QStringLiteral("AB$ Token | TokenScript$ w_1_1_citizen | TokenOwner$ You | ConditionChosenColor$ white");
    const LinkGate gate = LinkGate::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(gate.isSupported()) << joined(gate.reasons).toStdString();
    EXPECT_EQ(gate.chosenColor, QStringLiteral("white"));
    const QStringList reasons = linkReasons(line);
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
}

TEST(ConditionGatesSmallerKeys, TokenConditionChosenColorRefusesANonColor)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("AB$ Token | TokenScript$ w_1_1_citizen | TokenOwner$ You | ConditionChosenColor$ colorless"));
    EXPECT_FALSE(reasons.isEmpty());
}
