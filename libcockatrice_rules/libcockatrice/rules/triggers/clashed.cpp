// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Clashed: a player clashed and the outcome is known (CR 701.30), noted once the clash's effect link
// (minigame_expand.h) resolves. ValidPlayer$ is who clashed; Won$ True/False narrows to a win or a loss, absent
// matches either. The amount of cards involved, RememberClasher$ and a tie-breaking condition are not tracked, so a
// trigger that reads them stays manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseClashed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Clashed;
    eventparams::checkParams(trigger, spec, QStringLiteral("Clashed"),
                             {"ValidPlayer", "Won", "Execute", "TriggerZones", "OptionalDecider"});
    if (!trigger.has(QStringLiteral("ValidPlayer")) ||
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Clashed.ValidPlayer"));
    }
    const QString won = trigger.param(QStringLiteral("Won")).trimmed();
    if (won.isEmpty()) {
        spec.won = TriggerSpec::WonFilter::Any;
    } else if (won == QLatin1String("True")) {
        spec.won = TriggerSpec::WonFilter::Won;
    } else if (won == QLatin1String("False")) {
        spec.won = TriggerSpec::WonFilter::Lost;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:Clashed.Won"));
    }
}

bool clashedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return (spec.player == TriggerSpec::PlayerFilter::Any ||
            (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController) &&
           (spec.won == TriggerSpec::WonFilter::Any ||
            (spec.won == TriggerSpec::WonFilter::Won) == context.clashWon);
}

} // namespace

void registerClashedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Clashed");
    mode.apis = {QStringLiteral("Clashed")};
    mode.parse = parseClashed;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Clashed;
    rule.matches = clashedMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player clashes.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
