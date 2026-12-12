// Mode$ CounterAddedOnce: one or more counters of one kind were put on a permanent on a battlefield in one go (the
// server sees each counter change as one event, so there is nothing to batch). ValidCard$ is judged against the
// permanent, CounterType$ against the kind, and ValidSource$ against who put the counters there. Counters put on
// players (ValidPlayer$, energy), CounterAmount$ and PlayerTurn$ are not tracked and keep the trigger manual. Mode$
// CounterAdded (one trigger per counter) is a separate mode and stays manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

/// Forge counter name to the server's name (Server_Card::normalizeCounterType): lowercase, with the two P/T aliases.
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

void parseCounterAddedOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CounterAddedOnce;
    eventparams::checkParams(trigger, spec, QStringLiteral("CounterAddedOnce"),
                             {"ValidCard", "ValidSource", "CounterType", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    // ValidSource$ You / Opponent: who put the counters (the same filter CounterPlayerAddedAll reads).
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (source == QLatin1String("You")) {
        spec.activator = TriggerSpec::PlayerFilter::You;
    } else if (source == QLatin1String("Opponent")) {
        spec.activator = TriggerSpec::PlayerFilter::Opponent;
    } else if (!source.isEmpty()) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
    }
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAddedOnce.CounterType"));
    } else {
        spec.counterType = serverCounterType(type);
    }
}

/// Mode$ CounterPlayerAddedAll shares the CounterAddedOnce event (the server notes one event per kind of counter put
/// on a permanent). ValidObject$ is the permanent selector (`.inRealZoneBattlefield` is implied; a `Player`
/// alternative is dropped because counters on players are not tracked), ValidSource$ You / Opponent says who put the
/// counters. ValidObjectToSource$ and the like keep the trigger manual.
void parseCounterPlayerAddedAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    using Filter = TriggerSpec::PlayerFilter;
    spec.event = TriggerSpec::Event::CounterAddedOnce;
    eventparams::checkParams(trigger, spec, QStringLiteral("CounterPlayerAddedAll"),
                             {"ValidObject", "ValidSource", "CounterType", "Execute", "TriggerZones", "OptionalDecider"});
    QStringList kept;
    const QStringList alternatives = trigger.param(QStringLiteral("ValidObject")).trimmed().split(QLatin1Char(','));
    for (QString alt : alternatives) {
        alt = alt.trimmed();
        if (alt.isEmpty() || alt == QLatin1String("Player") || alt.startsWith(QLatin1String("Player."))) {
            continue;
        }
        const int dot = alt.indexOf(QLatin1Char('.'));
        if (dot >= 0) {
            QStringList quals = alt.mid(dot + 1).split(QLatin1Char('+'));
            quals.removeAll(QStringLiteral("inRealZoneBattlefield"));
            alt = alt.left(dot);
            if (!quals.isEmpty()) {
                alt += QLatin1Char('.') + quals.join(QLatin1Char('+'));
            }
        }
        kept.append(alt);
    }
    if (kept.isEmpty()) {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidObject.") +
                                trigger.param(QStringLiteral("ValidObject")).trimmed());
    } else {
        const QString valid = kept.join(QLatin1Char(','));
        spec.selfOnly = valid == QLatin1String("Card.Self");
        spec.validCard = eventparams::cardSelector(valid, spec, QStringLiteral("ValidObject"));
    }
    const QString source = trigger.param(QStringLiteral("ValidSource")).trimmed();
    if (source.isEmpty()) {
        spec.activator = Filter::Any;
    } else if (source == QLatin1String("You")) {
        spec.activator = Filter::You;
    } else if (source == QLatin1String("Opponent")) {
        spec.activator = Filter::Opponent;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-valid:ValidSource.") + source);
    }
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterPlayerAddedAll.CounterType"));
    } else {
        spec.counterType = serverCounterType(type);
    }
}

bool counterAddedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    using Filter = TriggerSpec::PlayerFilter;
    if (!spec.counterType.isEmpty() && spec.counterType != context.counterType) {
        return false;
    }
    if (spec.activator != Filter::Any &&
        (!context.sourceKnown || (spec.activator == Filter::You) != context.sourceIsController)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerCounterAddedOnceTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("CounterAddedOnce");
    mode.apis = {QStringLiteral("CounterAddedOnce")};
    mode.parse = parseCounterAddedOnce;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::CounterAddedOnce;
    rule.matches = counterAddedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When counters are put on a permanent.");
    mode.events.append(rule);
    registry.add(mode);

    // Parse-only: its trigger is offered through the CounterAddedOnce event rule above.
    TriggerMode all;
    all.name = QStringLiteral("CounterPlayerAddedAll");
    all.apis = {QStringLiteral("CounterPlayerAddedAll")};
    all.parse = parseCounterPlayerAddedAll;
    all.checksChain = true;
    registry.add(all);
}

} // namespace rules
