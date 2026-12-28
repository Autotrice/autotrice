// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Discarded: a card was discarded from a hand. ValidCard$ is judged against the discarded card (with its owner
// known), ValidPlayer$ against whoever discarded. ValidCause$ is read for the spell or ability that made them discard
// (`SpellAbility[.YouCtrl|.OppCtrl]`), whose controller an effect's discard records; any other cause keeps it manual.
// Mode$ DiscardedAll: the cards one player discarded in one command, as one batch (judged like ChangesZoneAll's).
// ValidCause$ is read the same way (the batch carries its command's cause). Not judged, so manual: Random$; "that many"
// amounts are not yet read. The server notes the event for the Discard effect and for cycling; a card a player moves
// from hand to graveyard by hand is not a discard to the server.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseDiscarded(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Discarded;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("Discarded"),
        {"ValidCard", "ValidPlayer", "ValidCause", "Execute", "TriggerZones", "OptionalDecider", "TriggerController"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Discarded.ValidPlayer"));
    }
    eventparams::readValidCause(trigger, spec, QStringLiteral("Discarded"));
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    // TriggerController$ TriggeredCardController: the trigger belongs to the discarded card's controller. For a card
    // that is the watcher itself that is the watcher's controller, so the ordinary offer already is that one; any
    // other card could belong to another player, which the offer can't route.
    const QString controller = trigger.param(QStringLiteral("TriggerController")).trimmed();
    if (!controller.isEmpty() && (controller != QLatin1String("TriggeredCardController") || !spec.selfOnly)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Discarded.TriggerController"));
    }
}

bool discardedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false; // the discarder is the card's owner, which the server records as its controller here
    }
    if (spec.validCauseSpellAbility) {
        // The cause's controller is known only for an effect's discard; an unknown cause never matches (as Forge).
        if (!context.sourceKnown) {
            return false;
        }
        if (spec.validCausePlayer != TriggerSpec::PlayerFilter::Any &&
            (spec.validCausePlayer == TriggerSpec::PlayerFilter::You) != context.sourceIsController) {
            return false;
        }
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

void parseDiscardedAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::DiscardedAll;
    eventparams::checkParams(trigger, spec, QStringLiteral("DiscardedAll"),
                             {"ValidCard", "ValidPlayer", "ValidCause", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:DiscardedAll.ValidPlayer"));
    }
    eventparams::readValidCause(trigger, spec, QStringLiteral("DiscardedAll"));
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
}

/// One player's discards of a command are one batch: it fires when the discarder is a player the trigger names and
/// at least one discarded card is a clear match for ValidCard$.
bool discardedAllMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCauseSpellAbility) {
        // The batch's cause is its command's spell or ability; an unknown cause never matches (as Forge).
        if (!context.sourceKnown) {
            return false;
        }
        if (spec.validCausePlayer != TriggerSpec::PlayerFilter::Any &&
            (spec.validCausePlayer == TriggerSpec::PlayerFilter::You) != context.sourceIsController) {
            return false;
        }
    }
    for (const CardFacts &facts : context.batch) {
        // The batch's controller is the discarder, as the watcher sees them.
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

void registerDiscardedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Discarded");
    mode.apis = {QStringLiteral("Discarded")};
    mode.parse = parseDiscarded;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Discarded;
    rule.matches = discardedMatches;
    rule.subjectOwnedByController = true;
    rule.defaultText = QStringLiteral("When a card is discarded.");
    mode.events.append(rule);
    registry.add(mode);

    TriggerMode all;
    all.name = QStringLiteral("DiscardedAll");
    all.apis = {QStringLiteral("DiscardedAll")};
    all.parse = parseDiscardedAll;
    all.checksChain = true;
    TriggerEventRule allRule;
    allRule.event = TriggerSpec::Event::DiscardedAll;
    allRule.matches = discardedAllMatches;
    allRule.subjectIsBatch = true;
    allRule.defaultText = QStringLiteral("When one or more cards are discarded.");
    all.events.append(allRule);
    registry.add(all);
}

} // namespace rules
