// Carry: a delayed Phase trigger with Static$ True (Emrakul, the Promised End: the controlled player takes an extra
// turn after the controlled turn). These scripts are made-up cards in Forge's syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:13\nTypes:Creature Eldrazi\nPT:13/13\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

// The chain wrapped around the delayed line (the real Emrakul shape). Only the deliberate ControlPlayer hold is left.
TEST(T8CarryPhaseStaticDelayedTrigger, ControlTurnThenExtraTurnKeepsOnlyTheNoClientHold)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "K:Flying\nK:Protection:Instant:instants\n"
        "T:Mode$ SpellCast | ValidCard$ Card.Self | Execute$ TrigControlPlayer | TriggerDescription$ When you cast "
        "CARDNAME, you gain control of target opponent during that player's next turn. After that turn, that player "
        "takes an extra turn.\n"
        "SVar:TrigControlPlayer:DB$ ControlPlayer | ValidTgts$ Opponent | SubAbility$ DBDelTrig\n"
        "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | DelayedTriggerDefinedPlayer$ Targeted | RememberObjects$ "
        "Targeted | Phase$ Cleanup | Execute$ DBAddTurn | Static$ True\n"
        "SVar:DBAddTurn:DB$ AddTurn | Defined$ DelayTriggerRemembered | NumTurns$ 1\n"));
    EXPECT_EQ(reasons, QStringList{QStringLiteral("controlPlayer:no-client")}) << reasons.join(',').toStdString();
}

// The delayed Static$ True Phase line on its own (no ControlPlayer): the targeted player takes an extra turn after
// their next turn's cleanup.
TEST(T8CarryPhaseStaticDelayedTrigger, StaticCleanupAddTurnForTheTargetedPlayerIsSupported)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "A:SP$ Pump | ValidTgts$ Opponent | SubAbility$ DBDelTrig\n"
        "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | DelayedTriggerDefinedPlayer$ Targeted | RememberObjects$ "
        "Targeted | Phase$ Cleanup | Execute$ DBAddTurn | Static$ True\n"
        "SVar:DBAddTurn:DB$ AddTurn | Defined$ DelayTriggerRemembered | NumTurns$ 1\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("trigger-param:Phase.Static"))) << reasons.join(',').toStdString();
}

// A static chain that would still have to choose a target stays manual with the Static reason.
TEST(T8CarryPhaseStaticDelayedTrigger, AChainThatTargetsKeepsTheStaticReason)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "A:SP$ Pump | ValidTgts$ Opponent | SubAbility$ DBDelTrig\n"
        "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | DelayedTriggerDefinedPlayer$ Targeted | RememberObjects$ "
        "Targeted | Phase$ Cleanup | Execute$ DBAddTurn | Static$ True\n"
        "SVar:DBAddTurn:DB$ AddTurn | ValidTgts$ Player | NumTurns$ 1\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("trigger-param:Phase.Static"))) << reasons.join(',').toStdString();
}
