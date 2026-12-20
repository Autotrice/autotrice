// Mode$ AttackerBlocked: an attacker became blocked, once however many creatures block it.
// ValidCard$ is judged against the attacker and ValidBlocker$ against any one of its blockers;
// ValidBlockerAmount$ compares how many of the blockers pass ValidBlocker$.

#include "../trigger_mode.h"
#include "blocks.h"

namespace rules
{

namespace
{

void parseAttackerBlocked(const ScriptAbility &trigger, TriggerSpec &spec)
{
    blockparams::parseBlock(trigger, spec, TriggerSpec::Event::AttackerBlocked, QStringLiteral("AttackerBlocked"), true,
                            {QStringLiteral("ValidBlockerAmount")});
    blockparams::parseBlockerAmount(trigger, spec);
}

bool matchesAttackerBlocked(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.validCard.matches(context.facts) != Match::Yes ||
        spec.validBlocker.matches(context.blocker) != Match::Yes) {
        return false;
    }
    return !spec.hasBlockerAmount ||
           spec.blockerAmount.test(blockparams::matchingBlockers(spec, context), spec.blockerAmount.value);
}

} // namespace

void registerAttackerBlockedTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("AttackerBlocked");
    mode.apis = {QStringLiteral("AttackerBlocked")};
    mode.parse = parseAttackerBlocked;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::AttackerBlocked;
    rule.matches = matchesAttackerBlocked;
    rule.subjectIsAttacker = true;
    rule.subjectIsLive = true;
    rule.subjectHasBlocker = true;
    rule.once = TriggerEventRule::Once::PerSubject;
    rule.defaultText = QStringLiteral("Whenever a creature becomes blocked.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
