// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ LifeGained: a player's life total went up. Conditions on the amount, the source or the turn keep the trigger
// manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseLifeGained(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::LifeGained;
    eventparams::checkParams(trigger, spec, QStringLiteral("LifeGained"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "FirstTime"});
    if (trigger.has(QStringLiteral("FirstTime"))) {
        if (trigger.param(QStringLiteral("FirstTime")).trimmed() == QLatin1String("True")) {
            spec.firstTime = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:LifeGained.FirstTime"));
        }
    }
    if (!trigger.has(QStringLiteral("ValidPlayer")) ||
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, &spec.playerActive,
                                   &spec.playerControls, eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:LifeGained.ValidPlayer"));
    }
}

bool lifeGainedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // FirstTime$ True: nothing was gained before this event this turn (-1, not tracked, never matches).
    if (spec.firstTime && context.priorLifeGained != 0) {
        return false;
    }
    eventparams::PlayerFacts facts;
    facts.isController = context.subjectIsController;
    facts.isTurnPlayer = context.subjectIsTurnPlayer;
    facts.isMonarch = context.subjectIsMonarch;
    facts.isEnchantedPlayer = context.subjectIsEnchantedPlayer;
    facts.isRemembered = context.subjectIsRemembered;
    facts.controlsRememberedCard = context.subjectControlsRemembered;
    return eventparams::playerFilterAccepts(spec, facts, context.subjectControlled);
}

} // namespace

void registerLifeGainedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("LifeGained");
    mode.apis = {QStringLiteral("LifeGained")};
    mode.parse = parseLifeGained;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::LifeGained;
    rule.matches = lifeGainedMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player gains life.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
