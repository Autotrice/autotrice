// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Drawn: a player drew a card. The card is never named (it is hidden), so ValidCard$ is read only for whose
// card it is. Number$ N ("your second card each turn") is the Nth card its drawer drew this turn: the server counts
// draws per player in the turn history and stamps each Drawn event with its ordinal. FirstCardInDrawStep$ True / False
// narrows to the first card its drawer draws in a draw step (Orcish Bowmasters matches every other one).

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseDrawn(const ScriptAbility &trigger, TriggerSpec &spec)
{
    using Filter = TriggerSpec::PlayerFilter;
    spec.event = TriggerSpec::Event::Drawn;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("Drawn"),
        {"ValidCard", "ValidPlayer", "Number", "Execute", "TriggerZones", "OptionalDecider", "FirstCardInDrawStep"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, &spec.playerActive,
                                   &spec.playerControls, eventparams::PlayerWords::Event)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Drawn.ValidPlayer"));
    }
    if (trigger.has(QStringLiteral("FirstCardInDrawStep"))) {
        const QString value = trigger.param(QStringLiteral("FirstCardInDrawStep")).trimmed();
        if (value == QLatin1String("True")) {
            spec.drawStep = TriggerSpec::DrawStepFilter::First;
        } else if (value == QLatin1String("False")) {
            spec.drawStep = TriggerSpec::DrawStepFilter::NotFirst;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Drawn.FirstCardInDrawStep"));
        }
    }
    if (trigger.has(QStringLiteral("Number"))) {
        bool ok = false;
        const int n = trigger.param(QStringLiteral("Number")).trimmed().toInt(&ok);
        if (ok && n >= 1) {
            spec.drawNumber = n;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Drawn.Number"));
        }
    }
    // A drawn card goes to its drawer's hand, so its owner and controller are the drawer.
    const QString card = trigger.param(QStringLiteral("ValidCard")).trimmed();
    if (card.isEmpty() || card == QLatin1String("Card")) {
        spec.activator = Filter::Any;
    } else if (card == QLatin1String("Card.YouCtrl") || card == QLatin1String("Card.YouOwn")) {
        spec.activator = Filter::You;
    } else if (card == QLatin1String("Card.OppOwn") || card == QLatin1String("Card.OppCtrl")) {
        spec.activator = Filter::Opponent;
    } else if (card == QLatin1String("Card.OwnedBy Player.EnchantedBy") ||
               card == QLatin1String("Card.OwnedBy EnchantedPlayer")) {
        // A drawn card is owned by its drawer, so this is the player the watcher (an Aura) enchants.
        spec.activator = Filter::Any;
        spec.activatorEnchantedBy = true;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidCard.") + card);
    }
}

bool filterAccepts(TriggerSpec::PlayerFilter filter, bool isController)
{
    return eventparams::playerAccepts(filter, 0, isController, false);
}

bool drawnMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // An unknown ordinal (-1) never matches a Number$ trigger: it stays quiet rather than fire on the wrong draw.
    // FirstCardInDrawStep$ True is only the first card of a draw step; False is every other draw, including draws
    // outside a draw step (they are never "the first card in the draw step").
    if ((spec.drawStep == TriggerSpec::DrawStepFilter::First && context.firstCardInDrawStep != 1) ||
        (spec.drawStep == TriggerSpec::DrawStepFilter::NotFirst && context.firstCardInDrawStep == 1)) {
        return false;
    }
    eventparams::PlayerFacts facts;
    facts.isController = context.subjectIsController;
    facts.isTurnPlayer = context.subjectIsTurnPlayer;
    facts.isMonarch = context.subjectIsMonarch;
    facts.isEnchantedPlayer = context.subjectIsEnchantedPlayer;
    facts.isRemembered = context.subjectIsRemembered;
    facts.controlsRememberedCard = context.subjectControlsRemembered;
    return eventparams::playerFilterAccepts(spec, facts, context.subjectControlled) &&
           filterAccepts(spec.activator, context.subjectIsController) &&
           (!spec.activatorEnchantedBy || context.subjectIsEnchantedPlayer) &&
           (spec.drawNumber == 0 || spec.drawNumber == context.drawNumber);
}

} // namespace

void registerDrawnTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Drawn");
    mode.apis = {QStringLiteral("Drawn")};
    mode.parse = parseDrawn;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Drawn;
    rule.matches = drawnMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a card is drawn.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
