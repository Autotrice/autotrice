// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ TurnFaceUp: a face-down permanent on a battlefield was turned face up (the flip command). ValidCard$ is
// judged against the permanent as it is face up. The trigger fires on any flip that turns the permanent face up. A
// flip sent with pay_cost pays the card's turn-face-up cost first (server_morph.cpp); a plain flip pays nothing, so
// whether turning it up was legal stays the players' business.
//
// ValidCause$ SpellAbility.YouCtrl / .OppCtrl: who turned it up (the morph or disguise payment is its controller's own
// special action). Only a paid flip knows its cause; a plain flip does not, so a ValidCause$ trigger is not offered for
// it and stays the players' business. TriggerZones$ Graveyard / Command watch like a battlefield watcher.
// Turning a permanent up is not it entering the battlefield (CR 708.8): no enter trigger sees it.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseTurnFaceUp(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::TurnFaceUp;
    eventparams::checkParams(trigger, spec, QStringLiteral("TurnFaceUp"),
                             {"ValidCard", "ValidCause", "Execute", "TriggerZones", "OptionalDecider"});
    using Filter = TriggerSpec::PlayerFilter;
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:TurnFaceUp.TriggerZones")));
    }
    const QString cause = trigger.param(QStringLiteral("ValidCause")).trimmed();
    if (cause.isEmpty()) {
        spec.activator = Filter::Any;
    } else if (cause == QLatin1String("SpellAbility.YouCtrl")) {
        spec.activator = Filter::You;
    } else if (cause == QLatin1String("SpellAbility.OppCtrl")) {
        spec.activator = Filter::Opponent;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidCause.") + cause);
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool turnFaceUpMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
    if (spec.activator != Filter::Any &&
        (!context.sourceKnown || (spec.activator == Filter::You) != context.sourceIsController)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTurnFaceUpTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("TurnFaceUp");
    mode.apis = {QStringLiteral("TurnFaceUp")};
    mode.parse = parseTurnFaceUp;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::TurnFaceUp;
    rule.matches = turnFaceUpMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent is turned face up.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
