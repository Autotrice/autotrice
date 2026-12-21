// Mode$ LifeLost: a player's life total went down. Optional PlayerTurn$ / OpponentTurn$ checks whose turn it is;
// conditions on the amount, cause or limits keep the trigger manual.
// Mode$ LifeLostAll: one or more players lost life in one command; offered once (TriggerSpec::BatchScope::Watcher)
// and TriggerCount$LifeAmount is the life lost in all.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseLifeLost(const ScriptAbility &trigger, TriggerSpec &spec, bool all)
{
    spec.event = TriggerSpec::Event::LifeLost;
    if (all) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    const QString mode = all ? QStringLiteral("LifeLostAll") : QStringLiteral("LifeLost");
    eventparams::checkParams(
        trigger, spec, mode,
        {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider", "PlayerTurn", "OpponentTurn", "LifeAmount"});
    if (!trigger.has(QStringLiteral("ValidPlayer")) ||
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    // LifeAmount$ <op><number>: the life this event lost, compared. An SVar operand would need the face's SVars
    // when the event is judged, so only a literal compare is read.
    if (trigger.has(QStringLiteral("LifeAmount"))) {
        if (ConditionCompare::parse(trigger.param(QStringLiteral("LifeAmount")), spec.lifeAmount) &&
            spec.lifeAmount.operandSVar.isEmpty()) {
            spec.hasLifeAmount = true;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".LifeAmount"));
        }
    }
    eventparams::parseTurnFilter(trigger, spec, mode);
}

bool lifeLostMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.hasLifeAmount &&
        (context.lifeAmount < 0 || !spec.lifeAmount.test(context.lifeAmount, spec.lifeAmount.value))) {
        return false;
    }
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

} // namespace

void registerLifeLostTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("LifeLost");
    mode.apis = {QStringLiteral("LifeLost"), QStringLiteral("LifeLostAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parseLifeLost(trigger, spec, trigger.api == QLatin1String("LifeLostAll"));
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::LifeLost;
    rule.matches = lifeLostMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player loses life.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
