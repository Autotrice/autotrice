// Mode$ Taps: a permanent became tapped. ValidCard$ is judged against the tapped permanent; a ValidPlayer$ (who
// tapped it) is not known to the server and keeps the trigger manual.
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
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider"});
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
