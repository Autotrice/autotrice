// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ CounterAddedOnce: one or more counters of one kind were put on a permanent on a battlefield, or on a
// player (energy, poison, ...) in one go (the server sees each counter change as one event, so there is nothing to
// batch). ValidCard$ is judged against the permanent, CounterType$ against the kind, ValidPlayer$ against the
// player the counters went on (or the permanent's controller for a card) and ValidSource$ against who put the
// counters there. CounterAmount$ is not tracked and keeps the trigger manual. Mode$
// CounterAdded (one trigger per counter) is a separate mode, counter_added.cpp. CounterRemovedOnce and CounterRemoved
// are parsed here too.
// Mode$ CounterAddedAll / CounterTypeAddedAll: counters on one or more permanents in one command, offered once
// (TriggerSpec::BatchScope::Watcher); TriggerCount$Amount is how many counters were put.

#include "../defined_spec.h"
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
    return playerCounterKey(lower); // a player's rad counter is "radiation" to the server
}

/// Counters only go on permanents on the battlefield, so `.inRealZoneBattlefield` says nothing more: it is dropped from
/// each comma alternative of @p text. With @p dropPlayers a `Player` alternative goes too (counters on players are not
/// tracked). Shared by ValidCard$ (CounterAddedOnce) and ValidObject$ (CounterPlayerAddedAll).
QStringList battlefieldAlternatives(const QString &text, bool dropPlayers)
{
    QStringList kept;
    for (QString alt : text.trimmed().split(QLatin1Char(','))) {
        alt = alt.trimmed();
        if (alt.isEmpty() ||
            (dropPlayers && (alt == QLatin1String("Player") || alt.startsWith(QLatin1String("Player."))))) {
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
    return kept;
}

void parseCounterAddedOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CounterAddedOnce;
    eventparams::checkParams(
        trigger, spec, QStringLiteral("CounterAddedOnce"),
        {"ValidCard", "ValidPlayer", "ValidSource", "CounterType", "Execute", "TriggerZones", "OptionalDecider"});
    const QString written = trigger.param(QStringLiteral("ValidCard")).trimmed();
    const QString valid = battlefieldAlternatives(written, false).join(QLatin1Char(','));
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    // ValidPlayer$: the player the counters went on (a player counter event), or the permanent's controller.
    const QString validPlayer = trigger.param(QStringLiteral("ValidPlayer")).trimmed();
    if (!validPlayer.isEmpty() && !eventparams::playerFilter(validPlayer, spec.player, &spec.playerActive)) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAddedOnce.ValidPlayer"));
    }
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

/// Mode$ CounterAddedAll: one or more counters were put on one or more permanents in one command. `Valid$` is the
/// permanent selector, CounterType$ the kind and ValidSource$ who put them. Offered once
/// (TriggerSpec::BatchScope::Watcher); TriggerCount$Amount is the number of counters put.
void parseCounterAddedAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CounterAddedOnce;
    spec.batchScope = TriggerSpec::BatchScope::Watcher;
    eventparams::checkParams(trigger, spec, QStringLiteral("CounterAddedAll"),
                             {"Valid", "CounterType", "ValidSource", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid = trigger.param(QStringLiteral("Valid")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("Valid"));
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidSource")), spec.activator)) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAddedAll.ValidSource"));
    }
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:CounterAddedAll.CounterType"));
    } else {
        spec.counterType = serverCounterType(type);
    }
}

/// Mode$ CounterTypeAddedAll: one or more counters of any kind were put on one or more permanents in one command.
/// ValidObject$ is the permanent selector; offered once (TriggerSpec::BatchScope::Watcher).
void parseCounterTypeAddedAll(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::CounterAddedOnce;
    spec.batchScope = TriggerSpec::BatchScope::Watcher;
    eventparams::checkParams(trigger, spec, QStringLiteral("CounterTypeAddedAll"),
                             {"ValidObject", "CounterType", "Execute", "TriggerZones", "OptionalDecider"});
    const QString valid =
        battlefieldAlternatives(trigger.param(QStringLiteral("ValidObject")), false).join(QLatin1Char(','));
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard = eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec,
                                               QStringLiteral("ValidObject"));
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (!type.isEmpty()) {
        if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
            spec.unsupported.append(QStringLiteral("trigger-param:CounterTypeAddedAll.CounterType"));
        } else {
            spec.counterType = serverCounterType(type);
        }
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
    eventparams::checkParams(
        trigger, spec, QStringLiteral("CounterPlayerAddedAll"),
        {"ValidObject", "ValidSource", "CounterType", "Execute", "TriggerZones", "OptionalDecider"});
    const QStringList kept = battlefieldAlternatives(trigger.param(QStringLiteral("ValidObject")), true);
    if (kept.isEmpty()) {
        const ValidSelector selector = ValidSelector::parse(trigger.param(QStringLiteral("ValidObject")).trimmed());
        eventparams::appendSelectorReasons(selector, spec.unsupported);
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

/// Mode$ CounterRemovedOnce / CounterRemoved: counters taken off a permanent (the server notes them from the one
/// counter mutator, so a removal paid as a cost counts too; a permanent leaving the battlefield, an undo or a copy
/// of counters is no removal). TriggerZones$ Exile reaches a face-up exiled card (suspend's time counters).
/// NewCounterAmount$ (CounterRemoved) is tested against the counters of that kind left. ValidPlayer$ (who removed
/// them) is compared with the event's counter actor; everything else keeps the trigger manual.
void parseCounterRemovedKind(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode, bool perCounter)
{
    spec.event = perCounter ? TriggerSpec::Event::CounterRemoved : TriggerSpec::Event::CounterRemovedOnce;
    QSet<QString> known = {"ValidCard", "CounterType", "ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"};
    if (perCounter) {
        known.insert(QStringLiteral("NewCounterAmount"));
    }
    eventparams::checkParams(trigger, spec, mode, known);
    const QString badZonesReason = QStringLiteral("trigger-param:") + mode + QStringLiteral(".TriggerZones");
    for (const QString &raw :
         trigger.param(QStringLiteral("TriggerZones")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Exile")) {
            if (!spec.unsupported.contains(badZonesReason)) {
                spec.unsupported.append(badZonesReason);
            }
            break;
        }
    }
    const QString valid = trigger.param(QStringLiteral("ValidCard")).trimmed();
    spec.selfOnly = valid == QLatin1String("Card.Self");
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidCard"));
    const QString type = trigger.param(QStringLiteral("CounterType")).trimmed();
    if (type.contains(QLatin1Char(',')) || type.compare(QStringLiteral("Any"), Qt::CaseInsensitive) == 0) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".CounterType"));
    } else {
        spec.counterType = serverCounterType(type);
    }
    // ValidPlayer$: who removed them, known from the event's counter actor. A word the filter cannot judge
    // (a designation, a remembered player) keeps the reason.
    if (trigger.has(QStringLiteral("ValidPlayer")) &&
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    if (perCounter && trigger.has(QStringLiteral("NewCounterAmount"))) {
        QString text = trigger.param(QStringLiteral("NewCounterAmount")).trimmed();
        bool plain = false;
        text.toInt(&plain);
        if (plain) {
            text.prepend(QStringLiteral("EQ"));
        }
        ConditionCompare compare;
        if (ConditionCompare::parse(text, compare) && compare.operandSVar.isEmpty() && !spec.counterType.isEmpty()) {
            spec.hasCounterAmount = true;
            spec.counterAmount = compare;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:CounterRemoved.NewCounterAmount"));
        }
    }
}

void parseCounterRemovedOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseCounterRemovedKind(trigger, spec, QStringLiteral("CounterRemovedOnce"), false);
}

void parseCounterRemoved(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseCounterRemovedKind(trigger, spec, QStringLiteral("CounterRemoved"), true);
}

/// The counters left (context.counterTotal, CounterRemoved only) are tested against NewCounterAmount$.
bool counterRemovedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    // One event may name several kinds, joined with commas (a +1/+1 and a -1/-1 counter cancelled together).
    if (!spec.counterType.isEmpty() &&
        !context.counterType.split(QLatin1Char(','), Qt::SkipEmptyParts).contains(spec.counterType)) {
        return false;
    }
    if (spec.hasCounterAmount && !spec.counterAmount.test(context.counterTotal, spec.counterAmount.value)) {
        return false;
    }
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (!context.sourceKnown || !eventparams::playerAccepts(spec.player, 0, context.sourceIsController, false))) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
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
    // ValidPlayer$: who the counters went on (the recipient of a player counter, or the permanent's controller).
    if (spec.player != Filter::Any &&
        !eventparams::playerAccepts(spec.player, spec.playerActive, context.subjectIsController,
                                    context.subjectIsTurnPlayer)) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerCounterAddedOnceTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("CounterAddedOnce");
    mode.apis = {QStringLiteral("CounterAddedOnce"), QStringLiteral("CounterAddedAll"),
                 QStringLiteral("CounterTypeAddedAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        if (trigger.api == QLatin1String("CounterAddedAll")) {
            parseCounterAddedAll(trigger, spec);
        } else if (trigger.api == QLatin1String("CounterTypeAddedAll")) {
            parseCounterTypeAddedAll(trigger, spec);
        } else {
            parseCounterAddedOnce(trigger, spec);
        }
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::CounterAddedOnce;
    rule.matches = counterAddedMatches;
    rule.subjectIsLive = true;
    rule.defaultText = QStringLiteral("When counters are put on a permanent or player.");
    mode.events.append(rule);
    registry.add(mode);

    // Parse-only: its trigger is offered through the CounterAddedOnce event rule above.
    TriggerMode all;
    all.name = QStringLiteral("CounterPlayerAddedAll");
    all.apis = {QStringLiteral("CounterPlayerAddedAll")};
    all.parse = parseCounterPlayerAddedAll;
    all.checksChain = true;
    registry.add(all);

    for (const bool perCounter : {false, true}) {
        TriggerMode removed;
        removed.name = QLatin1String(perCounter ? "CounterRemoved" : "CounterRemovedOnce");
        removed.apis = {removed.name};
        removed.parse = perCounter ? parseCounterRemoved : parseCounterRemovedOnce;
        removed.checksChain = true;
        TriggerEventRule removedRule;
        removedRule.event = perCounter ? TriggerSpec::Event::CounterRemoved : TriggerSpec::Event::CounterRemovedOnce;
        removedRule.matches = counterRemovedMatches;
        removedRule.subjectIsLive = true;
        removedRule.defaultText = QLatin1String(perCounter ? "When a counter is removed from a permanent."
                                                           : "When counters are removed from a permanent.");
        removed.events.append(removedRule);
        registry.add(removed);
    }
}

} // namespace rules
