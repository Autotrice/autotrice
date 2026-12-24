// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ AttackerBlocked: an attacker became blocked, once however many creatures block it.
// ValidCard$ is judged against the attacker and ValidBlocker$ against any one of its blockers;
// ValidBlockerAmount$ compares how many of the blockers pass ValidBlocker$.
// Mode$ AttackerBlockedOnce: one or more creatures became blocked in one declaration: offered once
// (TriggerSpec::BatchScope::Watcher) when any of the blocked attackers passes ValidCard$.
// Mode$ BlockersDeclared: one or more creatures blocked: the same batch, offered once per watcher with no selector
// of its own ("Whenever one or more creatures block").

#include "../trigger_mode.h"
#include "blocks.h"

namespace rules
{

namespace
{

void parseAttackerBlocked(const ScriptAbility &trigger, TriggerSpec &spec, bool once)
{
    if (once) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    blockparams::parseBlock(trigger, spec, TriggerSpec::Event::AttackerBlocked,
                            once ? QStringLiteral("AttackerBlockedOnce") : QStringLiteral("AttackerBlocked"), true,
                            {QStringLiteral("ValidBlockerAmount")});
    blockparams::parseBlockerAmount(trigger, spec);
}

void parseBlockersDeclared(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.batchScope = TriggerSpec::BatchScope::Watcher;
    blockparams::parseBlock(trigger, spec, TriggerSpec::Event::AttackerBlocked, QStringLiteral("BlockersDeclared"),
                            true);
}

bool matchesAttackerBlocked(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes ||
        spec.validBlocker.matches(context.blocker) != Match::Yes) {
        return false;
    }
    return !spec.hasBlockerAmount ||
           spec.blockerAmount.test(blockparams::matchingBlockers(spec, context), spec.blockerAmount.value);
}

} // namespace

void registerAttackerBlockedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AttackerBlocked");
    mode.apis = {QStringLiteral("AttackerBlocked"), QStringLiteral("AttackerBlockedOnce"),
                 QStringLiteral("BlockersDeclared")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        if (trigger.api == QLatin1String("BlockersDeclared")) {
            parseBlockersDeclared(trigger, spec);
        } else {
            parseAttackerBlocked(trigger, spec, trigger.api == QLatin1String("AttackerBlockedOnce"));
        }
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::AttackerBlocked;
    rule.matches = matchesAttackerBlocked;
    rule.subjectIsAttacker = true;
    rule.subjectIsLive = true;
    rule.subjectHasBlocker = true;
    rule.once = TriggerEventRule::Once::PerSubject;
    rule.defaultText = QStringLiteral("Whenever a creature becomes blocked.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
