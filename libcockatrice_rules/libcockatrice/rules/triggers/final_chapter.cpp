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

/// General Mode$ AbilityTriggered: "whenever a creature entering / attacking causes a triggered ability of that
/// creature to trigger". The server raises the event when it puts a permanent's own trigger on a stack for an Entered or
/// Attacks event; only that form (TriggeredOwnAbility$ True) and those two events are read, the rest stays manual.
void parseAbilityTriggered(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::AbilityTriggered;
    eventparams::checkParams(trigger, spec, spec.mode,
                             {"ValidMode", "ValidDestination", "ValidSource", "TriggeredOwnAbility", "Execute",
                              "TriggerZones", "OptionalDecider"});
    static const QSet<QString> raised = {"Attacks", "ChangesZone"};
    static const QSet<QString> tolerated = {"Attacks", "AttackersDeclared", "AttackersDeclaredOneTarget",
                                            "ChangesZone", "ChangesZoneAll"};
    const QString modeReason = QStringLiteral("trigger-param:AbilityTriggered.ValidMode");
    for (const QString &raw : trigger.param(QStringLiteral("ValidMode")).split(QLatin1Char(','))) {
        const QString name = raw.trimmed();
        if (raised.contains(name)) {
            spec.abilityTriggerModes.append(name);
        } else if (!tolerated.contains(name) && !spec.unsupported.contains(modeReason)) {
            spec.unsupported.append(modeReason);
        }
    }
    if (spec.abilityTriggerModes.isEmpty() && !spec.unsupported.contains(modeReason)) {
        spec.unsupported.append(modeReason);
    }
    // An entering creature's ability is the one raised; any other move (a death, a leave) is not.
    if (spec.abilityTriggerModes.contains(QStringLiteral("ChangesZone")) &&
        trigger.param(QStringLiteral("ValidDestination")).trimmed() != QLatin1String("Battlefield")) {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityTriggered.ValidDestination"));
    }
    if (trigger.param(QStringLiteral("TriggeredOwnAbility")).trimmed() != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:AbilityTriggered.TriggeredOwnAbility"));
    }
    spec.validCard = eventparams::cardSelector(trigger.param(QStringLiteral("ValidSource")), spec,
                                               QStringLiteral("ValidSource"));
}

void parseFinalChapter(const ScriptAbility &trigger, TriggerSpec &spec)
{
    const bool resolves = spec.mode == QLatin1String("AbilityResolves");
    if (!resolves && trigger.param(QStringLiteral("ValidMode")).trimmed() != QLatin1String("CounterAdded") &&
        !trigger.has(QStringLiteral("ValidSpellAbility"))) {
        parseAbilityTriggered(trigger, spec);
        return;
    }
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

bool abilityTriggeredMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    for (const QString &kind : context.activationKinds) {
        if (spec.abilityTriggerModes.contains(kind)) {
            return spec.validCard.matches(context.facts) == Match::Yes;
        }
    }
    return false;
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
    TriggerEventRule own;
    own.event = TriggerSpec::Event::AbilityTriggered;
    own.matches = abilityTriggeredMatches;
    own.subjectIsLive = true;
    own.defaultText = QStringLiteral("When a triggered ability of a permanent triggers.");
    mode.events.append(own);
    registry.add(mode);
}

} // namespace rules
