// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ RingTemptsYou: the Ring tempted a player (CR 701.54). A T: line with ValidCard$ ("whenever you choose a
// creature as your Ring-bearer") listens for RingTempts, whose subject is the chosen bearer: ValidCard$ is judged
// against it and ValidPlayer$ through its controller, the tempted player. A line without ValidCard$ ("whenever the Ring
// tempts you") listens for RingTemptsPlayer, which names only the tempted player, so it triggers even when that player
// controls no creature and chooses no bearer.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseRingTempts(const ScriptAbility &trigger, TriggerSpec &spec)
{
    eventparams::checkParams(trigger, spec, QStringLiteral("RingTemptsYou"),
                             {"ValidCard", "ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (valid.isEmpty()) {
        spec.event = TriggerSpec::Event::RingTemptsPlayer;
    } else {
        spec.event = TriggerSpec::Event::RingTempts;
        spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
    }
    if (trigger.has(QStringLiteral("ValidPlayer")) &&
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:RingTemptsYou.ValidPlayer"));
    }
}

bool ringTemptsMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player == TriggerSpec::PlayerFilter::You && !context.facts.youControl) {
        return false;
    }
    if (spec.player == TriggerSpec::PlayerFilter::Opponent && context.facts.youControl) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

bool ringTemptsPlayerMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

} // namespace

void registerRingTemptsTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("RingTemptsYou");
    mode.apis = {QStringLiteral("RingTemptsYou")};
    mode.parse = parseRingTempts;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::RingTempts;
    rule.matches = ringTemptsMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever you choose a creature as your Ring-bearer.");
    mode.events.append(rule);
    TriggerEventRule tempted;
    tempted.event = TriggerSpec::Event::RingTemptsPlayer;
    tempted.matches = ringTemptsPlayerMatches;
    tempted.subjectIsPlayer = true;
    tempted.defaultText = QStringLiteral("Whenever the Ring tempts you.");
    mode.events.append(tempted);
    registry.add(mode);
}

} // namespace rules
