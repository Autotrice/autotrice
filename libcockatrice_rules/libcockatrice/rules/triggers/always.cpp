// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Always: a state trigger (CR 603.8). It triggers whenever its gate (IsPresent$, CheckSVar$ and the like) is
// true, and not again while that instance is pending. The server looks after each command, next to the state-based
// actions. The gate is required, and it is not an intervening "if": it is not judged again as the ability resolves.
// LifeTotal$ / LifeAmount$ and ResolvingCheck$ are not read, so those triggers stay manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseAlways(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::State;
    spec.noResolvingCheck = true;
    eventparams::checkParams(trigger, spec, QStringLiteral("Always"), {"Execute", "TriggerZones", "OptionalDecider"});
    // Without a condition the server could never tell when the state holds.
    if (!trigger.has(QStringLiteral("IsPresent")) && !trigger.has(QStringLiteral("CheckSVar"))) {
        spec.unsupported.append(QStringLiteral("trigger-param:Always.(none)"));
    }
}

bool alwaysMatches(const TriggerSpec &, const TriggerContext &)
{
    return true; // the gate is the whole condition, and the server judges it
}

} // namespace

void registerAlwaysTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Always");
    mode.apis = {QStringLiteral("Always")};
    mode.parse = parseAlways;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::State;
    rule.matches = alwaysMatches;
    rule.subjectless = true;
    rule.defaultText = QStringLiteral("When the condition is met.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
