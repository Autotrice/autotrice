/** @file t8_349_condition_gates_smaller_keys_p3_test.cpp
 *  @brief T8-349 condition gates, smaller keys (part 3 of 4): the smaller condition keys read through the shared
 *         readers. `ConditionPresent$ You` beside `ConditionDefined$ Remembered` and `ConditionZone$` on an
 *         ImmediateTrigger, Forge's `IsPresent$` / `PresentZone$` spelling on the same link, `Activation$ Metalcraft`
 *         on a mana ability, and `Player.isMonarch` in `ConditionPlayerContains$`. Made-up cards and SVars.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/link_condition.h>
#include <libcockatrice/rules/player_spec.h>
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

/// The SVar an ImmediateTrigger's Execute$ names, so the link has something to run.
const QMap<QString, QString> kExecute{{QStringLiteral("Trig"), QStringLiteral("DB$ Draw | NumCards$ 1")}};

} // namespace

// IMMEDIATE-TRIGGER-PLAYER-FORM: ConditionPresent$ You beside ConditionDefined$ Remembered counts the players
// an earlier link remembered (Elektra: "when you do" after the damage to you), as the shared LinkCondition reads it.
TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerReadsARememberedPlayerForm)
{
    const QString line =
        QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | ConditionDefined$ Remembered | ConditionPresent$ You");
    EXPECT_TRUE(linkReasons(line, kExecute).isEmpty()) << joined(linkReasons(line, kExecute)).toStdString();
    // The shared reader names the player form, so the server counts remembered players rather than cards.
    const LinkCondition condition = LinkCondition::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(condition.isSupported()) << joined(condition.reasons).toStdString();
    EXPECT_EQ(condition.rememberedPlayerForm, QStringLiteral("You"));
}

TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerNeedsRememberedForAPlayerWord)
{
    // Without ConditionDefined$ Remembered a player word names no cards to count: the selector gate refuses it.
    const QStringList reasons =
        linkReasons(QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | ConditionPresent$ You"), kExecute);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ImmediateTrigger.ConditionPresent")))
        << joined(reasons).toStdString();
}

// IMMEDIATE-TRIGGER-CONDITION-ZONE: ConditionZone$ names the zone the count is over (Sigil of Myrkul: "if there are
// four or more creature cards in your graveyard"). An unknown zone stays manual.
TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerCountsConditionZone)
{
    const QString line = QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | ConditionPresent$ Creature.YouOwn | "
                                        "ConditionZone$ Graveyard | ConditionCompare$ GE4");
    EXPECT_TRUE(linkReasons(line, kExecute).isEmpty()) << joined(linkReasons(line, kExecute)).toStdString();
}

TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerRefusesAnUnknownConditionZone)
{
    const QStringList reasons = linkReasons(
        QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | ConditionPresent$ Creature.YouOwn | ConditionZone$ "
                       "Command"),
        kExecute);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ImmediateTrigger.ConditionZone")))
        << joined(reasons).toStdString();
}

// IMMEDIATE-TRIGGER-ISPRESENT: Forge's own presence spelling on the reflexive trigger (Earthbender Ascension:
// "if it has four or more quest counters on it").
TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerReadsIsPresent)
{
    const QString line =
        QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | IsPresent$ Card.Self+counters_GE4_QUEST");
    EXPECT_TRUE(linkReasons(line, kExecute).isEmpty()) << joined(linkReasons(line, kExecute)).toStdString();
}

TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerReadsPresentZoneAndCompare)
{
    const QString line = QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | IsPresent$ Card.Creature | "
                                        "PresentZone$ Graveyard | PresentCompare$ GE2");
    EXPECT_TRUE(linkReasons(line, kExecute).isEmpty()) << joined(linkReasons(line, kExecute)).toStdString();
}

TEST(T8_349ConditionGatesSmallerKeysP3, ImmediateTriggerRefusesPresentZoneAlone)
{
    const QStringList reasons =
        linkReasons(QStringLiteral("DB$ ImmediateTrigger | Execute$ Trig | PresentZone$ Graveyard"), kExecute);
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ImmediateTrigger.IsPresent"))) << joined(reasons).toStdString();
}

// MANA-ACTIVATION: Activation$ Metalcraft on a mana ability is read into the mana condition the server checks on
// activation (Mox Opal, Urza's Workshop), instead of vetoing the whole line.
TEST(T8_349ConditionGatesSmallerKeysP3, ManaActivationMetalcraftIsReadIntoTheCondition)
{
    const QStringList reasons =
        faceAbilityReasons(QStringLiteral("Name:Test Mox\nManaCost:0\nTypes:Artifact\n"
                                          "A:AB$ Mana | Cost$ T | Produced$ Any | Activation$ Metalcraft\nOracle:x\n"));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons).toStdString();
    const StaticCondition gate = StaticCondition::parseParams(
        ScriptAbility::parse(QStringLiteral("AB$ Mana | Cost$ T | Produced$ Any | Activation$ Metalcraft")));
    EXPECT_TRUE(gate.conditional);
    EXPECT_EQ(gate.named, QStringLiteral("Metalcraft"));
    EXPECT_TRUE(gate.isSupported()) << joined(gate.reasons).toStdString();
}

TEST(T8_349ConditionGatesSmallerKeysP3, ManaActivationUnknownWordStaysManual)
{
    const QStringList reasons =
        faceAbilityReasons(QStringLiteral("Name:Test Mox\nManaCost:0\nTypes:Artifact\n"
                                          "A:AB$ Mana | Cost$ T | Produced$ Any | Activation$ NoSuchWord\nOracle:x\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Mana.Activation"))) << joined(reasons).toStdString();
}

// CONDITION-PLAYER-CONTAINS: isMonarch is a player property the shared player reader names (M'Baku: "if that player
// is the monarch").
TEST(T8_349ConditionGatesSmallerKeysP3, PlayerSpecNamesMonarch)
{
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.isMonarch"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::IsMonarch);
}

TEST(T8_349ConditionGatesSmallerKeysP3, PumpConditionPlayerContainsMonarch)
{
    const QString line = QStringLiteral("DB$ Pump | Defined$ Self | ConditionPlayerDefined$ TriggeredDefendingPlayer | "
                                        "ConditionPlayerContains$ Player.isMonarch | NumAtt$ +1");
    const LinkGate gate = LinkGate::parse(ScriptAbility::parse(line));
    EXPECT_TRUE(gate.isSupported()) << joined(gate.reasons).toStdString();
    EXPECT_EQ(gate.playerContains, QStringLiteral("Player.isMonarch"));
    EXPECT_TRUE(linkReasons(line).isEmpty()) << joined(linkReasons(line)).toStdString();
}
