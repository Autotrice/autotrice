// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Blocks: a creature was declared as a blocker. ValidCard$ is judged against the blocker and ValidBlocked$
// against the attacker it blocks (once per blocker and attacker; the trigger is offered once per blocker). Other
// parameters (IsPresent$ and the like) keep the trigger manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseBlocks(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Blocks;
    eventparams::checkParams(trigger, spec, QStringLiteral("Blocks"),
                             {"ValidCard", "ValidBlocked", "Execute", "TriggerZones", "OptionalDecider"});
    QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (valid.isEmpty()) {
        valid = QStringLiteral("Card");
    }
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
    QString blocked = trigger.param(QStringLiteral("ValidBlocked")).trimmed();
    if (blocked.isEmpty()) {
        blocked = QStringLiteral("Card");
    }
    spec.validBlocked = eventparams::cardSelector(blocked, spec, QStringLiteral("ValidBlocked"));
}

bool blocksMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // `facts` is the blocker; `blocker` carries the attacker it blocks.
    return spec.validCard.matches(context.facts) == Match::Yes &&
           spec.validBlocked.matches(context.blocker) == Match::Yes;
}

} // namespace

void registerBlocksTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Blocks");
    mode.apis = {QStringLiteral("Blocks")};
    mode.parse = parseBlocks;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Blocks;
    rule.matches = blocksMatches;
    rule.subjectIsLive = true;
    rule.subjectIsBlocker = true;
    rule.subjectHasBlocker = true;
    rule.once = TriggerEventRule::Once::PerSubject;
    rule.defaultText = QStringLiteral("Whenever a creature blocks.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
