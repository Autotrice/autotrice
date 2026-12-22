// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Cycled: a card was cycled (discarded from a hand by paying its Cycling cost). Two kinds of line exist: the
// cycled card's own ("When you cycle CARDNAME", `ValidCard$ Card.Self`, no zone), which the server offers to the
// card as a last-known self, and a permanent's ("Whenever you cycle a card", `TriggerZones$ Battlefield`), judged
// against the cycled card. The cycled card's owner is whoever cycled it. `ValidPlayer$` is who cycled it.
// FirstTime$ and CheckSVar$ are not tracked and keep the trigger manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseCycled(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Cycled;
    eventparams::checkParams(trigger, spec, QStringLiteral("Cycled"),
                             {"ValidCard", "ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Cycled.ValidPlayer"));
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
}

bool cycledMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // The cycled card is in a graveyard, so it is only ever the source of its own line; a permanent's line never
    // matches it as the source.
    if (spec.selfOnly != context.facts.isSource) {
        return false;
    }
    const bool you = context.facts.youControl;
    if (spec.player != TriggerSpec::PlayerFilter::Any && (spec.player == TriggerSpec::PlayerFilter::You) != you) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerCycledTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Cycled");
    mode.apis = {QStringLiteral("Cycled")};
    mode.parse = parseCycled;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Cycled;
    rule.matches = cycledMatches;
    rule.subjectOwnedByController = true;
    rule.watchesLeavers = true; // the cycled card sees itself cycled
    rule.defaultText = QStringLiteral("When a card is cycled.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
