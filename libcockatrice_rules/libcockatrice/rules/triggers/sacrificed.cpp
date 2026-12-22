// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Sacrificed: a permanent was sacrificed by an effect (Sacrifice, SacrificeAll) or as the cost of a mana
// ability. ValidCard$ is judged against the permanent as it last was; ValidPlayer$ (You, Opponent, Player) against
// whoever sacrificed it, who is always its controller. A permanent a player drags to the graveyard by hand is not a
// sacrifice and offers nothing. Origin$ and Destination$ narrow where it came from and went (the battlefield, and the
// zone the move landed in, which a replacement may change); the rest keeps the trigger manual.
// Mode$ SacrificedOnce: one or more permanents were sacrificed in one command; offered once
// (TriggerSpec::BatchScope::Watcher), ValidCard$ matching any of them.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseSacrificed(const ScriptAbility &trigger, TriggerSpec &spec, bool once)
{
    spec.event = TriggerSpec::Event::Sacrificed;
    if (once) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    const QString mode = once ? QStringLiteral("SacrificedOnce") : QStringLiteral("Sacrificed");
    eventparams::checkParams(
        trigger, spec, mode,
        {"ValidCard", "ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "Origin", "Destination"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    eventparams::parseZones(trigger.param(QStringLiteral("Origin")), QStringLiteral("Origin"), spec.originZones, spec);
    eventparams::parseZones(trigger.param(QStringLiteral("Destination")), QStringLiteral("Destination"),
                            spec.destinationZones, spec);
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

bool sacrificedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // Only a player's own permanents are sacrificed by them: the sacrificer is the permanent's controller.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    // Origin$ / Destination$: the zone it left and the zone it landed in. A zone the event did not record
    // (no move seen) does not match a named one, so the trigger is not offered on a guess.
    if ((!spec.originZones.isEmpty() && !spec.originZones.contains(context.originZone)) ||
        (!spec.destinationZones.isEmpty() && !spec.destinationZones.contains(context.destinationZone))) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerSacrificedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Sacrificed");
    mode.apis = {QStringLiteral("Sacrificed"), QStringLiteral("SacrificedOnce")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parseSacrificed(trigger, spec, trigger.api == QLatin1String("SacrificedOnce"));
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Sacrificed;
    rule.matches = sacrificedMatches;
    rule.watchesLeavers = true; // the sacrificed permanent sees itself and the others sacrificed with it
    rule.defaultText = QStringLiteral("Whenever a permanent is sacrificed.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
