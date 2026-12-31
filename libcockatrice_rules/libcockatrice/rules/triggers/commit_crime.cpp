// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ CommitCrime (CR 700.13): a player targeted an opponent, something an opponent controls, or a card in an
// opponent's graveyard with a spell or ability they control. The server notes at most one event per spell or ability
// (Server_AbstractPlayer::cmdCreateArrow). ValidPlayer$ You / Opponent (or none: any player) is who committed it;
// PlayerTurn$ / OpponentTurn$ check whose turn it is. Any other parameter keeps the trigger manual.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseCommitCrime(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CommitCrime;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("CommitCrime"),
        {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "PlayerTurn", "OpponentTurn"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:CommitCrime.ValidPlayer"));
    }
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        // A graveyard or command zone watcher judges the event like a battlefield one (TriggerSpec::watchZones).
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:CommitCrime.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:CommitCrime.TriggerZones"));
    }
    eventparams::parseTurnFilter(trigger, spec, QStringLiteral("CommitCrime"));
}

bool commitCrimeMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

} // namespace

void registerCommitCrimeTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("CommitCrime");
    mode.apis = {QStringLiteral("CommitCrime")};
    mode.parse = parseCommitCrime;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::CommitCrime;
    rule.matches = commitCrimeMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player commits a crime.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
