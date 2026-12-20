// Mode$ Untaps: a permanent became untapped. ValidCard$ is judged against the untapped permanent.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseUntaps(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::Untaps;
    eventparams::checkParams(trigger, spec, QStringLiteral("Untaps"),
                             {"ValidCard", "Execute", "TriggerZones", "OptionalDecider", "Phase"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidCard"));
    // Phase$: only in that step (The Ninth Doctor: "during your untap step"). The offer loop compares it with the
    // phase the event happened in.
    if (trigger.has(QStringLiteral("Phase")) &&
        !eventparams::parsePhaseSteps(trigger.param(QStringLiteral("Phase")), false, spec.eventPhases)) {
        spec.eventPhases.clear();
        spec.unsupported.append(QStringLiteral("trigger-param:Untaps.Phase"));
    }
}

bool untappedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerUntapsTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("Untaps");
    mode.apis = {QStringLiteral("Untaps")};
    mode.parse = parseUntaps;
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
