// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ UnlockDoor: a Room's door was unlocked. The server notes the event when a Room enters the battlefield cast as
// one of its halves, and when a Room on the battlefield is switched to a half that was still locked (the player paid
// that door's cost by hand). The Room's showing half is the door just unlocked, so ThisDoor$ True holds by
// construction and a trigger printed on the other half is never read. ValidPlayer$ You is the Room's controller (who
// unlocks it); ValidCard$ Card.Self is the Room itself. Any other player or card filter stays manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseUnlockDoor(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DoorUnlocked;
    eventparams::checkParams(trigger, spec, QStringLiteral("UnlockDoor"),
                             {"ValidPlayer", "ValidCard", "ThisDoor", "Execute", "TriggerZones", "OptionalDecider"});
    const QString player = trigger.param(QStringLiteral("ValidPlayer")).trimmed();
    if (!player.isEmpty() && player != QLatin1String("You")) {
        spec.unsupported.append(QStringLiteral("trigger-param:UnlockDoor.ValidPlayer"));
    }
    if (trigger.has(QStringLiteral("ThisDoor")) &&
        trigger.param(QStringLiteral("ThisDoor")).trimmed() != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:UnlockDoor.ThisDoor"));
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (valid != QLatin1String("Card.Self")) {
        spec.unsupported.append(QStringLiteral("trigger-valid:") +
                                (valid.isEmpty() ? QStringLiteral("(none)") : valid));
    }
    spec.selfOnly = true;
    spec.validCard = eventparams::cardSelector(QStringLiteral("Card.Self"), spec, QStringLiteral("ValidCard"));
}

bool unlockDoorMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return context.facts.youControl && spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerUnlockDoorTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("UnlockDoor");
    mode.apis = {QStringLiteral("UnlockDoor")};
    mode.parse = parseUnlockDoor;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::DoorUnlocked;
    rule.matches = unlockDoorMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When you unlock this door.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
