// Mode$ BecomesTarget: a permanent became the target of a spell or ability on a stack (an arrow from a stack card).
// ValidTarget$ is judged against the permanent; ValidSource$ only for who controls the source (SpellAbility.YouCtrl
// or .OppCtrl); ValidSource$ Spell[.YouCtrl|.OppCtrl] also requires the source be a spell, not an ability. A player as
// target, Spell.Aura / Spell.Self sources, FirstTime$ and any Valiant$ other than True keep the trigger
// manual. Valiant$ True (first time each turn it is targeted by a spell or ability you control) is a once-a-turn limit,
// counted per offer like ActivationLimit$ 1 (a declined offer gives its use back, a small deviation).

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseBecomesTarget(const ScriptAbility &trigger, TriggerSpec &spec)
{
    using Filter = TriggerSpec::PlayerFilter;
    spec.event = TriggerSpec::Event::BecomesTarget;
    QSet<QString> known = {"ValidTarget", "ValidSource", "Execute", "TriggerZones", "OptionalDecider"};
    if (trigger.param(QStringLiteral("Valiant")).trimmed() == QLatin1String("True")) {
        known.insert(QStringLiteral("Valiant"));
        spec.activationLimit = 1;
    }
    eventparams::checkParams(trigger, spec, QStringLiteral("BecomesTarget"), known);
    const QString target = trigger.param(QStringLiteral("ValidTarget")).trimmed();
    spec.selfOnly = target == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(target, spec, QStringLiteral("ValidTarget"));
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (source.isEmpty() || source == QLatin1String("SpellAbility")) {
        spec.activator = Filter::Any;
    } else if (source == QLatin1String("SpellAbility.YouCtrl")) {
        spec.activator = Filter::You;
    } else if (source == QLatin1String("SpellAbility.OppCtrl")) {
        spec.activator = Filter::Opponent;
    } else if (source == QLatin1String("Spell")) {
        spec.activator = Filter::Any;
        spec.sourceSpellOnly = true;
    } else if (source == QLatin1String("Spell.YouCtrl")) {
        spec.activator = Filter::You;
        spec.sourceSpellOnly = true;
    } else if (source == QLatin1String("Spell.OppCtrl")) {
        spec.activator = Filter::Opponent;
        spec.sourceSpellOnly = true;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
    }
}

bool targetMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
    if (spec.sourceSpellOnly && !context.sourceIsSpell) {
        return false;
    }
    if (spec.activator != Filter::Any &&
        (!context.sourceKnown || (spec.activator == Filter::You) != context.sourceIsController)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerBecomesTargetTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("BecomesTarget");
    mode.apis = {QStringLiteral("BecomesTarget")};
    mode.parse = parseBecomesTarget;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::BecomesTarget;
    rule.matches = targetMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When a permanent becomes the target of a spell or ability.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
