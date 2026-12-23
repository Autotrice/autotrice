// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ AbilityResolves / AbilityTriggered for a Saga's final chapter (SAGA-S3). "Whenever the final chapter ability of
// a Saga you control resolves" (AbilityResolves, ValidSpellAbility$ Ability.LastChapter or Triggered.LastChapter) and
// "whenever the final chapter of a Saga you control triggers" (AbilityTriggered, ValidMode$ CounterAdded). The Saga is
// the subject; ValidSource$ is judged against it. Any other spell ability keeps the trigger manual. An
// ActivationLimit$ is not enforced: the offer is a token the controller can decline, and its text names the limit.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseFinalChapter(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const bool resolves = spec.mode == QLatin1String("AbilityResolves");
    spec.event = resolves ? TriggerSpec::Event::ChapterResolved : TriggerSpec::Event::ChapterTriggered;
    QSet<QString> known = {"ValidSource", "ValidSpellAbility", "Execute", "TriggerZones", "OptionalDecider",
                           "ActivationLimit"};
    if (!resolves) {
        known.insert(QStringLiteral("ValidMode"));
    }
    eventparams::checkParams(trigger, spec, spec.mode, known);
    const QString ability = trigger.param(QStringLiteral("ValidSpellAbility")).trimmed();
    const bool abilityOk = ability == QLatin1String("Triggered.LastChapter") ||
                           (resolves && ability == QLatin1String("Ability.LastChapter"));
    if (!abilityOk) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + spec.mode + QStringLiteral(".ValidSpellAbility"));
    }
    if (!resolves && trigger.param(QStringLiteral("ValidMode")).trimmed() != QLatin1String("CounterAdded")) {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityTriggered.ValidMode"));
    }
    spec.validCard = eventparams::cardSelector(trigger.param(QStringLiteral("ValidSource")), spec,
                                               QStringLiteral("ValidSource"));
}

bool sagaMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerFinalChapterTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("FinalChapter");
    mode.apis = {QStringLiteral("AbilityResolves"), QStringLiteral("AbilityTriggered")};
    mode.parse = parseFinalChapter;
    mode.checksChain = true;
    TriggerEventRule resolved;
    resolved.event = TriggerSpec::Event::ChapterResolved;
    resolved.matches = sagaMatches;
    resolved.subjectIsLive = true;
    resolved.defaultText = QStringLiteral("When the final chapter ability of a Saga resolves.");
    mode.events.append(resolved);
    TriggerEventRule triggered = resolved;
    triggered.event = TriggerSpec::Event::ChapterTriggered;
    triggered.defaultText = QStringLiteral("When the final chapter of a Saga triggers.");
    mode.events.append(triggered);
    registry.add(mode);
}

} // namespace rules
