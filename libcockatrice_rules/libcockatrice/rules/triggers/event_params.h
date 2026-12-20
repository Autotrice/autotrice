#ifndef COCKATRICE_RULES_TRIGGERS_EVENT_PARAMS_H
#define COCKATRICE_RULES_TRIGGERS_EVENT_PARAMS_H

// Parameter handling the event trigger modes (Drawn, Taps, LifeGained, BecomesTarget) share.

#include "../script_support.h"
#include "../trigger_spec.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

namespace rules
{
namespace eventparams
{

/// Reads a Forge player expression into a filter; false when it names more than You, Opponent or any player.
inline bool playerFilter(const QString &text, TriggerSpec::PlayerFilter &out)
{
    const QString who = text.trimmed();
    if (who.isEmpty() || who == QLatin1String("Player")) {
        out = TriggerSpec::PlayerFilter::Any;
    } else if (who == QLatin1String("You")) {
        out = TriggerSpec::PlayerFilter::You;
    } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player.Opponent")) {
        out = TriggerSpec::PlayerFilter::Opponent;
    } else {
        return false;
    }
    return true;
}

/// True when every zone of a `TriggerZones$` list is one a watcher can sit in (battlefield, graveyard, exile or the
/// command zone); TriggerSpec::watchZones carries the zones themselves.
inline bool watchZonesSupported(const QString &triggerZones)
{
    for (const QString &raw : triggerZones.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString zone = raw.trimmed();
        if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Graveyard") &&
            zone != QLatin1String("Exile") && zone != QLatin1String("Command")) {
            return false;
        }
    }
    return true;
}

/// Every parameter outside @p known keeps a `trigger-param:<mode>.<key>` reason; "Secondary" is bookkeeping.
/// OptionalDecider$ You is declining the offered token, anything else needs a prompt. TriggerZones$ must name zones a
/// watcher can sit in.
inline void
checkParams(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode, const QSet<QString> &known)
{
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary")) {
            continue;
        }
        const bool badDecider =
            key == QLatin1String("OptionalDecider") && param.second.trimmed() != QLatin1String("You");
        const bool badZones = key == QLatin1String("TriggerZones") && !watchZonesSupported(param.second.trimmed());
        if (!known.contains(key) || badDecider || badZones) {
            spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QLatin1Char('.') + key);
        }
    }
}

/// Appends the reasons for a card selector to @p out, in the same `valid:<prop>` shape the effect parsers emit: one
/// per failing property, so a property that blocks several parameters groups under one tag. An empty selector names
/// no property: it gets its own `valid:(none)` tag.
inline void appendSelectorReasons(const ValidSelector &selector, QStringList &out)
{
    if (selector.source.isEmpty()) {
        out.append(QStringLiteral("valid:(none)"));
        return;
    }
    for (const QString &part : selector.unsupported) {
        const QString reason = QStringLiteral("valid:") + part;
        if (!out.contains(reason)) {
            out.append(reason);
        }
    }
}

/// A card selector the server can judge: supported, and not about the trigger's own attachments.
inline ValidSelector cardSelector(const QString &text, TriggerSpec &spec, const QString &key)
{
    Q_UNUSED(key); // the failing property is what the reason names now; naming the parameter is its own slice
    const ValidSelector selector = ValidSelector::parse(text.trimmed());
    appendSelectorReasons(selector, spec.unsupported);
    return selector;
}

/// Forge zone name to the server's zone name; empty for a zone the server has no representation for.
inline QString serverZone(const QString &forge)
{
    static const QHash<QString, QString> zones = {{"Battlefield", "table"}, {"Graveyard", "grave"}, {"Hand", "hand"},
                                                  {"Library", "deck"},      {"Exile", "rfg"},       {"Stack", "stack"},
                                                  {"Command", "command"}};
    return zones.value(forge);
}

/// Fills @p out from a Forge zone list; an empty list or "Any" leaves it empty (every zone).
inline void parseZones(const QString &text, const QString &key, QStringList &out, TriggerSpec &spec)
{
    for (const QString &raw : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString forge = raw.trimmed();
        if (forge == QLatin1String("Any")) {
            out.clear();
            return;
        }
        const QString zone = serverZone(forge);
        if (zone.isEmpty()) {
            spec.unsupported.append(QStringLiteral("trigger-zone:") + key + QLatin1Char('.') + forge);
        } else if (!out.contains(zone)) {
            out.append(zone);
        }
    }
}

/// Parses optional PlayerTurn$ True / OpponentTurn$ True into @p spec.turn.
inline void parseTurnFilter(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode)
{
    const bool yourTurn = trigger.param(QStringLiteral("PlayerTurn")).trimmed() == QLatin1String("True");
    const bool theirTurn = trigger.param(QStringLiteral("OpponentTurn")).trimmed() == QLatin1String("True");
    if ((trigger.has(QStringLiteral("PlayerTurn")) && !yourTurn) ||
        (trigger.has(QStringLiteral("OpponentTurn")) && !theirTurn) || (yourTurn && theirTurn)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".Turn"));
    } else if (yourTurn) {
        spec.turn = TriggerSpec::TurnFilter::YourTurn;
    } else if (theirTurn) {
        spec.turn = TriggerSpec::TurnFilter::OpponentTurn;
    }
}

} // namespace eventparams
} // namespace rules

#endif
