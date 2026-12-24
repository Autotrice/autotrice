// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ ChangesZoneAll: one or more cards moved together from one zone to another. It fires once per batch, however
// many of its cards match ValidCards$. A batch is the cards of one move (a hand-made drag of several cards, one
// effect's move, one state-based action), so the server hands over one event per batch with every card in it.
// Origin$ and Destination$ are comma lists of zones ("Any" or nothing is every zone). ValidCause$ is read only as
// `LandAbility` (the cards moved because a land was played), inverted by InvertValidCause$ True; other limits such as
// ActivationLimit$ and ResolvedLimit$ are judged centrally, and any other cause keeps the trigger manual.
// Mode$ Milled / MilledOnce / MilledAll: cards put from a library into a graveyard. Milled is offered per card (the
// ZoneChanged event), MilledOnce once per player who milled and MilledAll once in the command
// (TriggerSpec::BatchScope). ValidPlayer$ names the milled player, ValidCard$ judges each milled card.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseChangesZoneAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::ChangesZoneAll;
    eventparams::checkParams(trigger, spec, QStringLiteral("ChangesZoneAll"),
                             {"ValidCards", "Origin", "Destination", "Execute", "TriggerZones", "OptionalDecider",
                              "PlayerTurn", "OpponentTurn", "ValidCause", "InvertValidCause"});
    eventparams::parseTurnFilter(trigger, spec, QStringLiteral("ChangesZoneAll"));
    // ValidCause$ LandAbility: the batch moved because a land was played. InvertValidCause$ True wants the others
    // (Deep Gnome Terramancer: lands that entered without being played). Every other cause stays manual.
    const QString cause = trigger.param(QStringLiteral("ValidCause")).trimmed();
    if (!cause.isEmpty()) {
        if (cause == QLatin1String("LandAbility")) {
            spec.validCauseLandAbility = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZoneAll.ValidCause"));
        }
    }
    const QString invert = trigger.param(QStringLiteral("InvertValidCause")).trimmed();
    if (!invert.isEmpty()) {
        if (invert == QLatin1String("True") && spec.validCauseLandAbility) {
            spec.invertValidCause = true;
        } else if (invert != QLatin1String("False") || !spec.validCauseLandAbility) {
            spec.unsupported.append(QStringLiteral("trigger-param:ChangesZoneAll.InvertValidCause"));
        }
    }
    eventparams::parseZones(trigger.param(QStringLiteral("Origin")), QStringLiteral("Origin"), spec.originZones, spec);
    eventparams::parseZones(trigger.param(QStringLiteral("Destination")), QStringLiteral("Destination"),
                            spec.destinationZones, spec);
    spec.validCard =
        eventparams::cardSelector(trigger.param(QStringLiteral("ValidCards")), spec, QStringLiteral("ValidCards"));
}

/// `Milled` (one card at a time, the ZoneChanged event), `MilledOnce` (once per player) and `MilledAll` (once).
void parseMilled(const ScriptAbility &trigger, TriggerSpec &spec, bool batch, bool once)
{
    const QString mode = once    ? QStringLiteral("MilledOnce")
                         : batch ? QStringLiteral("MilledAll")
                                 : QStringLiteral("Milled");
    spec.event = batch ? TriggerSpec::Event::ChangesZoneAll : TriggerSpec::Event::ZoneChanged;
    if (once) {
        spec.batchScope = TriggerSpec::BatchScope::Player;
    } else if (batch) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    eventparams::checkParams(
        trigger, spec, mode,
        {"ValidPlayer", "ValidCard", "Execute", "TriggerZones", "OptionalDecider", "PlayerTurn", "OpponentTurn"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    eventparams::parseTurnFilter(trigger, spec, mode);
    spec.originZones = {QStringLiteral("deck")};
    spec.destinationZones = {QStringLiteral("grave")};
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

/// Fires when the batch went the way the trigger names and at least one of its cards is a clear match.
bool batchMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    if ((!spec.originZones.isEmpty() && !spec.originZones.contains(context.originZone)) ||
        (!spec.destinationZones.isEmpty() && !spec.destinationZones.contains(context.destinationZone))) {
        return false;
    }
    if (spec.validCauseLandAbility) {
        // Every card of one move has the same cause, so one played land speaks for the batch.
        bool played = false;
        for (const CardFacts &facts : context.batch) {
            played = played || facts.landPlayCause;
        }
        if (played == spec.invertValidCause) {
            return false;
        }
    }
    for (const CardFacts &facts : context.batch) {
        // ValidPlayer$ (MilledOnce / MilledAll): the player the cards came from.
        if (spec.player != TriggerSpec::PlayerFilter::Any &&
            (spec.player == TriggerSpec::PlayerFilter::You) != facts.youControl) {
            continue;
        }
        if (spec.validCard.matches(facts) == Match::Yes) {
            return true;
        }
    }
    return false;
}

} // namespace

void registerChangesZoneAllTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("ChangesZoneAll");
    mode.apis = {QStringLiteral("ChangesZoneAll"), QStringLiteral("Milled"), QStringLiteral("MilledOnce"),
                 QStringLiteral("MilledAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        if (trigger.api == QLatin1String("Milled")) {
            parseMilled(trigger, spec, false, false);
        } else if (trigger.api == QLatin1String("MilledOnce")) {
            parseMilled(trigger, spec, true, true);
        } else if (trigger.api == QLatin1String("MilledAll")) {
            parseMilled(trigger, spec, true, false);
        } else {
            parseChangesZoneAll(trigger, spec);
        }
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::ChangesZoneAll;
    rule.matches = batchMatches;
    rule.subjectIsBatch = true;
    rule.watchesLeavers = true;
    rule.defaultText = QStringLiteral("When one or more cards change zones.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
