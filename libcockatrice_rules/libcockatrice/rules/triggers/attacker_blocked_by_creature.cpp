// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ AttackerBlockedByCreature: one blocker was declared for an attacker (once per attacker and blocker).
// ValidCard$ is judged against the attacker, ValidBlocker$ against that blocker and ValidBlocked$ against the
// attacker that was blocked.

#include "../trigger_mode.h"
#include "blocks.h"

namespace rules
{

namespace
{

void parseAttackerBlockedByCreature(const ScriptAbility &trigger, TriggerSpec &spec)
{
    blockparams::parseBlock(trigger, spec, TriggerSpec::Event::AttackerBlockedByCreature,
                            QStringLiteral("AttackerBlockedByCreature"), true, {QStringLiteral("ValidBlocked")});
    // Like Blocks' ValidBlocked$: the attacker that was blocked. Absent names any card.
    QString blocked = trigger.param(QStringLiteral("ValidBlocked")).trimmed();
    if (blocked.isEmpty()) {
        blocked = QStringLiteral("Card");
    }
    spec.validBlocked = eventparams::cardSelector(blocked, spec, QStringLiteral("ValidBlocked"));
}

bool matchesAttackerBlockedByCreature(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes &&
           spec.validBlocker.matches(context.blocker) == Match::Yes &&
           spec.validBlocked.matches(context.facts) == Match::Yes;
}

} // namespace

void registerAttackerBlockedByCreatureTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AttackerBlockedByCreature");
    mode.apis = {QStringLiteral("AttackerBlockedByCreature")};
    mode.parse = parseAttackerBlockedByCreature;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::AttackerBlockedByCreature;
    rule.matches = matchesAttackerBlockedByCreature;
    rule.subjectIsAttacker = true;
    rule.subjectIsLive = true;
    rule.subjectHasBlocker = true;
    rule.defaultText = QStringLiteral("Whenever a creature is blocked by a creature.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
