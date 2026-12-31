// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ FullyUnlock (CR 709.5i): a Room's second door was unlocked, so it has both doors unlocked. The server notes it
// from the same two places as UnlockDoor (an unlock that takes the Room from one unlocked door to two). ValidCard$ is
// judged against the Room as it stands on the battlefield; ValidPlayer$ You is the Room's controller (who unlocked
// it). Secondary$ is bookkeeping. Any other player filter, or no card filter, stays manual.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseFullyUnlock(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::FullyUnlock;
    eventparams::checkParams(trigger, spec, QStringLiteral("FullyUnlock"),
                             {"ValidPlayer", "ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString player = trigger.param(QStringLiteral("ValidPlayer")).trimmed();
    if (!player.isEmpty() && player != QLatin1String("You")) {
        spec.unsupported.append(QStringLiteral("trigger-param:FullyUnlock.ValidPlayer"));
    }
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        // A graveyard or command zone watcher judges the event like a battlefield one (TriggerSpec::watchZones).
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:FullyUnlock.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:FullyUnlock.TriggerZones"));
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    // `Card.Room` is the type Room: the selector reads a bare type word, so drop the redundant `Card.`.
    QString text = valid;
    static const QRegularExpression compound(QStringLiteral("[.+,!]"));
    if (text.startsWith(QLatin1String("Card.")) &&
        !text.mid(5).contains(compound) && text != QLatin1String("Card.Self") &&
        text != QLatin1String("Card.Other")) {
        text = text.mid(5);
    }
    spec.validCard = eventparams::cardSelector(text, spec, QStringLiteral("ValidCard"));
}

bool fullyUnlockMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return context.facts.youControl && spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerFullyUnlockTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("FullyUnlock");
    mode.apis = {QStringLiteral("FullyUnlock")};
    mode.parse = parseFullyUnlock;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::FullyUnlock;
    rule.matches = fullyUnlockMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When you fully unlock a Room.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
