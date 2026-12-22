// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Transformed: a double-faced permanent on a battlefield turned over to its other face (a transform effect, or
// the player flipping its face by hand). ValidCard$ is judged against the permanent as it is after the turn. A
// permanent that enters already transformed does not fire it (the server notes only a change of face on a permanent
// that was already there), and a Room switching halves is an unlocked door, not a transform. ValidCard$ filters are
// the shared selector's; Secondary$ is bookkeeping for a card whose enters-or-transforms text is two triggers.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseTransformed(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Transformed;
    eventparams::checkParams(trigger, spec, QStringLiteral("Transformed"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool transformedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTransformedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Transformed");
    mode.apis = {QStringLiteral("Transformed")};
    mode.parse = parseTransformed;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Transformed;
    rule.matches = transformedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent transforms.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
