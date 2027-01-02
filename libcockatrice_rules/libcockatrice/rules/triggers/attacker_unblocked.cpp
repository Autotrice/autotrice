// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ AttackerUnblocked: an attacker was left unblocked once the blockers were confirmed.
// ValidCard$ is judged against the attacker and ValidDefender$ against the player or planeswalker it attacked.
// Mode$ AttackerUnblockedOnce: the batch form: one offer per watcher when one or more attackers pass, however many
// there were; ValidAttackingPlayer$ judges whose attacker it was (the watcher's controller or an opponent).

#include "../trigger_mode.h"
#include "blocks.h"

namespace rules
{

namespace
{

void parseAttackerUnblocked(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const bool once = trigger.api == QLatin1String("AttackerUnblockedOnce");
    if (once) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    blockparams::parseBlock(
        trigger, spec, TriggerSpec::Event::AttackerUnblocked,
        once ? QStringLiteral("AttackerUnblockedOnce") : QStringLiteral("AttackerUnblocked"), false,
        {QStringLiteral("ValidDefender"), QStringLiteral("ValidDefenders"), QStringLiteral("ValidAttackingPlayer")},
        /*skipOptionalDecider=*/true);
    if (!eventparams::readOptionalDecider(trigger, spec)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".OptionalDecider"));
    }
    blockparams::parseValidDefender(trigger, spec);
    blockparams::parseAttackingPlayer(trigger, spec);
}

bool matchesAttackerUnblocked(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes ||
        !spec.validDefender.accepts(blockparams::defenderFacts(context))) {
        return false;
    }
    return spec.attackingPlayer == TriggerSpec::PlayerFilter::Any ||
           (spec.attackingPlayer == TriggerSpec::PlayerFilter::You) == context.attackerIsController;
}

} // namespace

void registerAttackerUnblockedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AttackerUnblocked");
    mode.apis = {QStringLiteral("AttackerUnblocked"), QStringLiteral("AttackerUnblockedOnce")};
    mode.parse = parseAttackerUnblocked;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::AttackerUnblocked;
    rule.matches = matchesAttackerUnblocked;
    rule.subjectIsAttacker = true;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a creature attacks and isn't blocked.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
