// Mode$ TapsForMana: a permanent was tapped for mana through the server's mana path. ValidCard$ is judged against the
// tapped permanent, Activator$ (You, Opponent) against whoever tapped it (its controller), and Produced$ against the
// mana letters the tap added.
//
// A trigger with `Static$ True` is a triggered mana ability (rule 605.1b): it adds its mana at once, never on a stack.
// The server does that in the mana path (manaBonuses, MANA-S7), so such a trigger is never offered here; it counts as
// supported only when manaBonuses can read it (see checkTrigger). Any other effect goes on the stack as an offer.

#include "../trigger_mode.h"
#include "event_params.h"

#include <QHash>

namespace rules
{

namespace
{

void parseTapsForMana(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::TapsForMana;
    eventparams::checkParams(trigger, spec, QStringLiteral("TapsForMana"),
                             {"ValidCard", "Activator", "Produced", "Static", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("Activator")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:TapsForMana.Activator"));
    }
    const QString produced = trigger.param(QStringLiteral("Produced")).trimmed();
    static const QString letters = QStringLiteral("WUBRGC");
    bool ok = true;
    for (const QChar c : produced) {
        ok = ok && letters.contains(c);
    }
    if (produced == QLatin1String("Chosen") || produced == QLatin1String("ChosenColor")) {
        // The colour the trigger's source chose, matched against what the tap added.
        spec.producedChosen = true;
    } else if (!ok) {
        spec.unsupported.append(QStringLiteral("trigger-param:TapsForMana.Produced"));
    } else {
        spec.produced = produced;
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidCard"));
    if (trigger.param(QStringLiteral("Static")).trimmed() == QLatin1String("True")) {
        spec.staticMana = true;
    }
}

bool tapsForManaMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.staticMana) {
        return false; // added by the mana path, not offered
    }
    // The tapper is the permanent's controller: Activator$ You / Opponent is read from that.
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.facts.youControl) {
        return false;
    }
    for (const QChar c : spec.produced) {
        if (!context.produced.contains(c)) {
            return false;
        }
    }
    if (spec.producedChosen) {
        static const QHash<QString, QChar> letters = {
            {"White", 'W'}, {"Blue", 'U'}, {"Black", 'B'}, {"Red", 'R'}, {"Green", 'G'}};
        const QChar chosen = letters.value(context.sourceChosenColor, QChar());
        if (!context.sourceChosenKnown || chosen.isNull() || !context.produced.contains(chosen)) {
            return false;
        }
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTapsForManaTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("TapsForMana");
    mode.apis = {QStringLiteral("TapsForMana")};
    mode.parse = parseTapsForMana;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::TapsForMana;
    rule.matches = tapsForManaMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("Whenever a permanent is tapped for mana.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
