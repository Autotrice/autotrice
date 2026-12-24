// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ Scry and Mode$ Surveil: a player scried or surveilled (one event per resolved Scry or Surveil, however many
// cards it looked at). ValidPlayer$ is who did it. The amount looked at, ToBottom$ and FirstTime$ are not tracked, so a
// trigger that reads them stays manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseLook(const ScriptAbility &trigger, TriggerSpec &spec, TriggerSpec::Event event, const QString &mode)
{
    spec.event = event;
    QSet<QString> known = {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"};
    if (event == TriggerSpec::Event::Scry) {
        known.insert(QStringLiteral("ToBottom"));
    }
    eventparams::checkParams(trigger, spec, mode, known);
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    // ToBottom$ True / False on Scry: whether one or more cards were put on the bottom of the library.
    if (event == TriggerSpec::Event::Scry && trigger.has(QStringLiteral("ToBottom"))) {
        const QString text = trigger.param(QStringLiteral("ToBottom")).trimmed();
        if (text == QLatin1String("True")) {
            spec.lookToBottom = 1;
        } else if (text == QLatin1String("False")) {
            spec.lookToBottom = -1;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:Scry.ToBottom"));
        }
    }
}

void parseScry(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseLook(trigger, spec, TriggerSpec::Event::Scry, QStringLiteral("Scry"));
}

void parseSurveil(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseLook(trigger, spec, TriggerSpec::Event::Surveil, QStringLiteral("Surveil"));
}

bool lookMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.lookToBottom != 0) {
        if (!context.scryBottomKnown) {
            return false;
        }
        if ((context.scryBottom > 0) != (spec.lookToBottom > 0)) {
            return false;
        }
    }
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

void registerLook(TriggerModeRegistry &registry,
                  const QString &name,
                  TriggerSpec::Event event,
                  void (*parse)(const ScriptAbility &, TriggerSpec &),
                  const QString &text)
{
    TriggerMode mode;
    mode.name = name;
    mode.apis = {name};
    mode.parse = parse;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = event;
    rule.matches = lookMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = text;
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace

void registerLibraryLookTriggers(TriggerModeRegistry &registry)
{
    registerLook(registry, QStringLiteral("Scry"), TriggerSpec::Event::Scry, parseScry,
                 QStringLiteral("When a player scries."));
    registerLook(registry, QStringLiteral("Surveil"), TriggerSpec::Event::Surveil, parseSurveil,
                 QStringLiteral("When a player surveils."));
}

} // namespace rules
