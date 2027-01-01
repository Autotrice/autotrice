// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Untaps: a permanent became untapped. ValidCard$ is judged against the untapped permanent.
// Mode$ UntapAll: one or more permanents became untapped in one command; ValidCards$ is judged against each,
// ValidPlayer$ against who controls them and Phase$ / PlayerTurn$ narrow when. Offered once
// (TriggerSpec::BatchScope::Watcher).

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

#include <QRegularExpression>

namespace rules
{

namespace
{

void parseUntaps(const ScriptAbility &trigger, TriggerSpec &spec, bool all)
{
    spec.event = TriggerSpec::Event::Untaps;
    if (all) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    const QString mode = all ? QStringLiteral("UntapAll") : QStringLiteral("Untaps");
    QSet<QString> known = {"ValidPlayer", "Execute",    "TriggerZones", "OptionalDecider",
                           "Phase",       "PlayerTurn", "OpponentTurn", "TriggerController"};
    known.insert(all ? QStringLiteral("ValidCards") : QStringLiteral("ValidCard"));
    eventparams::checkParams(trigger, spec, mode, known);
    const QString key = all ? QStringLiteral("ValidCards") : QStringLiteral("ValidCard");
    const QString valid = trigger.param(key).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, key);
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    eventparams::parseTurnFilter(trigger, spec, mode);
    // Phase$: only in that step (The Ninth Doctor: "during your untap step"). The offer loop compares it with the
    // phase the event happened in.
    if (trigger.has(QStringLiteral("Phase")) &&
        !eventparams::parsePhaseSteps(trigger.param(QStringLiteral("Phase")), false, spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".Phase"));
    }
    // TriggerController$ TriggeredCardController: the ability belongs to the controller of the card that untapped.
    // When the selector names the watcher itself (`Card.Self`, `Card.EffectSource`) or only cards its controller
    // controls (`YouCtrl`), that is the watcher's controller and nothing changes. A `Static$ True` line runs in the
    // causing command, so it can belong to the card's controller instead (spec.triggerControllerIsCard); an ordinary
    // offer would be put on another player's stack, so it stays manual, as does any other value.
    if (trigger.has(QStringLiteral("TriggerController"))) {
        bool youCtrlOnly = !valid.isEmpty();
        for (const QString &alt : valid.split(QLatin1Char(','))) {
            static const QRegularExpression selectorSep(QStringLiteral("[.+]"));
            const QStringList tokens = alt.trimmed().split(selectorSep);
            youCtrlOnly = youCtrlOnly && (tokens.contains(QStringLiteral("YouCtrl")) ||
                                          tokens.contains(QStringLiteral("EffectSource")));
        }
        const bool cardController =
            trigger.param(QStringLiteral("TriggerController")).trimmed() == QLatin1String("TriggeredCardController");
        const bool sameController = spec.selfOnly || youCtrlOnly;
        const QString reason = QStringLiteral("trigger-param:") + mode + QStringLiteral(".TriggerController");
        if (cardController && (sameController || spec.staticCleanup)) {
            spec.triggerControllerIsCard = !sameController;
            settle(spec.unsupported, RefusalReason::fromLegacy(reason));
        } else if (!spec.unsupported.contains(reason)) {
            spec.unsupported.append(reason);
        }
    }
}

bool untappedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerUntapsTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Untaps");
    mode.apis = {QStringLiteral("Untaps"), QStringLiteral("UntapAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parseUntaps(trigger, spec, trigger.api == QLatin1String("UntapAll"));
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::Untaps;
    rule.matches = untappedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent becomes untapped.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
