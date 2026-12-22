// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ CounterAdded: one trigger for each counter put on a permanent on a battlefield (Mode$ CounterAddedOnce is the
// batched form). The server notes one event per counter, so a permanent that gets three counters in one go is offered
// the trigger three times. ValidCard$ is judged against the permanent, CounterType$ against the kind, and
// CounterAmount$ (EQ4, GE3, ...) against how many counters of that kind the permanent has once this one is on.
// ValidSource$ You / Opponent is who put the counter there. Counters on players, any other ValidSource$, PlayerTurn$
// and a CounterType$ list keep the trigger manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

QString serverCounterType(const QString &forge)
{
    const QString lower = forge.trimmed().toLower();
    if (lower == QLatin1String("p1p1")) {
        return QStringLiteral("+1/+1");
    }
    if (lower == QLatin1String("m1m1")) {
        return QStringLiteral("-1/-1");
    }
    return lower;
}

void parseCounterAdded(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CounterAdded;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("CounterAdded"),
        {"ValidCard", "ValidSource", "CounterType", "CounterAmount", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidSource")), spec.activator)) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAdded.ValidSource"));
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAdded.CounterType"));
    } else {
        spec.counterType = serverCounterType(type);
    }
    if (trigger.has(QStringLiteral("CounterAmount"))) {
        ConditionCompare compare;
        if (ConditionCompare::parse(trigger.param(QStringLiteral("CounterAmount")).trimmed(), compare) &&
            compare.operandSVar.isEmpty() && !spec.counterType.isEmpty()) {
            spec.hasCounterAmount = true;
            spec.counterAmount = compare;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:CounterAdded.CounterAmount"));
        }
    }
}

bool counterAddedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (!spec.counterType.isEmpty() && spec.counterType != context.counterType) {
        return false;
    }
    if (spec.activator != TriggerSpec::PlayerFilter::Any &&
        (!context.sourceKnown || (spec.activator == TriggerSpec::PlayerFilter::You) != context.sourceIsController)) {
        return false;
    }
    if (spec.hasCounterAmount && !spec.counterAmount.test(context.counterTotal, spec.counterAmount.value)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerCounterAddedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("CounterAdded");
    mode.apis = {QStringLiteral("CounterAdded")};
    mode.parse = parseCounterAdded;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::CounterAdded;
    rule.matches = counterAddedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a counter is put on a permanent.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
