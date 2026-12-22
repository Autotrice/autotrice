// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ BecomeMonstrous: a permanent on a battlefield became monstrous (a Monstrosity effect resolved on it while it
// was not monstrous yet). ValidCard$ is judged against the permanent. Forge's Adapt and BecomeRenowned modes are not
// parsed: the server keeps no adapted or renowned flag for them to read, so those triggers stay manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseBecomeMonstrous(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::BecomeMonstrous;
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomeMonstrous"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidCard"));
}

bool becomeMonstrousMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerBecomeMonstrousTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomeMonstrous");
    mode.apis = {QStringLiteral("BecomeMonstrous")};
    mode.parse = parseBecomeMonstrous;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomeMonstrous;
    rule.matches = becomeMonstrousMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent becomes monstrous.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
