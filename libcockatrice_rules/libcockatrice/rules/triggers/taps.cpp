// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Taps: a permanent became tapped. ValidCard$ is judged against the tapped permanent; ValidPlayer$ (who
// tapped it) is compared with the event's source controller.
// Mode$ TapAll: one or more permanents became tapped in one command; ValidCards$ is judged against each and the
// trigger is offered once (TriggerSpec::BatchScope::Watcher).

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseTaps(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Taps;
    eventparams::checkParams(trigger, spec, QStringLiteral("Taps"),
                             {"ValidCard", "ValidPlayer", "ValidActivatingPlayer", "Attacker", "Teamwork", "Execute",
                              "TriggerZones", "OptionalDecider"});
    if (trigger.has(QStringLiteral("ValidPlayer")) &&
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, &spec.playerActive)) {
        spec.unsupported.append(QStringLiteral("trigger-param:Taps.ValidPlayer"));
    }
    // ValidActivatingPlayer$ is the same actor as ValidPlayer$ on a tap (who tapped it): an alias read by the same
    // shared player filter.
    if (trigger.has(QStringLiteral("ValidActivatingPlayer"))) {
        if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidActivatingPlayer")), spec.player,
                                       &spec.playerActive)) {
            spec.unsupported.append(QStringLiteral("trigger-param:Taps.ValidActivatingPlayer"));
        }
    }
    // Teamwork$ True / False: whether the tap paid a teamwork additional cost. The server never offers a teamwork
    // cost, so every tap it raises is False: False is always true and supported; True could never fire, so it stays
    // manual until that cost is automated.
    if (trigger.has(QStringLiteral("Teamwork"))) {
        const QString text = trigger.param(QStringLiteral("Teamwork")).trimmed();
        if (text == QLatin1String("True")) {
            spec.tapTeamwork = 1;
            spec.unsupported.append(QStringLiteral("trigger-param:Taps.Teamwork"));
        } else if (text == QLatin1String("False")) {
            spec.tapTeamwork = -1;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Taps.Teamwork"));
        }
    }
    // Attacker$ True / False: whether the tap came from declaring the permanent an attacker. The server marks the
    // tap it raises from the declaration.
    if (trigger.has(QStringLiteral("Attacker"))) {
        const QString text = trigger.param(QStringLiteral("Attacker")).trimmed();
        if (text == QLatin1String("True")) {
            spec.tapAttacker = 1;
        } else if (text == QLatin1String("False")) {
            spec.tapAttacker = -1;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Taps.Attacker"));
        }
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
}

void parseTapAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Taps;
    spec.batchScope = TriggerSpec::BatchScope::Watcher;
    eventparams::checkParams(trigger, spec, QStringLiteral("TapAll"),
                             {"ValidCards", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCards")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCards"));
}

bool tappedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // ValidPlayer$: who tapped it, known from the event's source controller. An unknown actor never matches.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (!context.sourceKnown || !eventparams::playerAccepts(spec.player, 0, context.sourceIsController, false))) {
        return false;
    }
    // `+Active` / `+!Active`: the tapper is, or is not, the turn player. Unknown never matches.
    if (spec.playerActive != 0 && (!context.sourceTurnKnown || (spec.playerActive > 0) != context.sourceIsTurnPlayer)) {
        return false;
    }
    // Attacker$ True / False: whether the tap came from the declaration of an attacker.
    if (spec.tapAttacker != 0 && (spec.tapAttacker > 0) != context.tappedAsAttacker) {
        return false;
    }
    // Teamwork$ True / False: whether the tap paid a teamwork cost.
    if (spec.tapTeamwork != 0 && (spec.tapTeamwork > 0) != context.tappedForTeamwork) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTapsTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Taps");
    mode.apis = {QStringLiteral("Taps"), QStringLiteral("TapAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        if (trigger.api == QLatin1String("TapAll")) {
            parseTapAll(trigger, spec);
        } else {
            parseTaps(trigger, spec);
        }
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Taps;
    rule.matches = tappedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent becomes tapped.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
