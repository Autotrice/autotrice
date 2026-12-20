#include "panharmonicon_static.h"

#include "script_support.h"

#include <QHash>
#include <QSet>
#include <optional>

namespace rules
{
namespace
{

/// A Forge zone name as the server's zone name ("table", "grave", ...); empty when there is no such zone.
QString serverZoneName(const QString &forgeZone)
{
    static const QHash<QString, QString> zones = {{QStringLiteral("Battlefield"), QStringLiteral("table")},
                                                  {QStringLiteral("Graveyard"), QStringLiteral("grave")},
                                                  {QStringLiteral("Hand"), QStringLiteral("hand")},
                                                  {QStringLiteral("Library"), QStringLiteral("deck")},
                                                  {QStringLiteral("Exile"), QStringLiteral("rfg")},
                                                  {QStringLiteral("Stack"), QStringLiteral("stack")},
                                                  {QStringLiteral("Command"), QStringLiteral("command")}};
    return zones.value(forgeZone);
}

/// The trigger modes a Panharmonicon static may cover (each is one the trigger engine offers), and what its
/// ValidCause$ is judged against. A mode not listed keeps the static manual.
std::optional<PanharmoniconStatic::Cause> causeForMode(const QString &mode)
{
    using Cause = PanharmoniconStatic::Cause;
    static const QHash<QString, Cause> modes = {
        {QStringLiteral("ChangesZone"), Cause::Moved},
        {QStringLiteral("ChangesZoneAll"), Cause::Moved},
        {QStringLiteral("Attacks"), Cause::Attacker},
        {QStringLiteral("AttackersDeclared"), Cause::Attacker},
        {QStringLiteral("AttackersDeclaredOneTarget"), Cause::Attacker},
        {QStringLiteral("SpellCast"), Cause::Spell},
        {QStringLiteral("SpellCastOrCopy"), Cause::Spell},
        {QStringLiteral("Drawn"), Cause::None},
        {QStringLiteral("LifeGained"), Cause::Player},
        {QStringLiteral("Discarded"), Cause::Subject},
        {QStringLiteral("DiscardedAll"), Cause::Subject},
        {QStringLiteral("Sacrificed"), Cause::Subject},
        {QStringLiteral("CounterAdded"), Cause::Subject},
        {QStringLiteral("CounterAddedOnce"), Cause::Subject},
        {QStringLiteral("CounterRemoved"), Cause::Subject},
        {QStringLiteral("CounterRemovedOnce"), Cause::Subject},
        {QStringLiteral("TurnFaceUp"), Cause::Subject},
    };
    const auto it = modes.constFind(mode);
    return it == modes.constEnd() ? std::nullopt : std::optional<Cause>(it.value());
}

} // namespace

PanharmoniconStatic PanharmoniconStatic::parse(const ScriptAbility &ability)
{
    PanharmoniconStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode")) {
        return result;
    }
    const bool disable = ability.api == QLatin1String("DisableTriggers");
    if (!disable && ability.api != QLatin1String("Panharmonicon")) {
        return result;
    }
    result.isPanharmonicon = true;
    result.disable = disable;

    static const QSet<QString> allowed = {"ValidMode", "ValidCard",   "ValidCause",     "Destination",
                                          "Origin",    "ValidPlayer", "ValidActivator", "ValidZone"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || allowed.contains(key) || StaticCondition::isGateKey(key)) {
            continue;
        }
        // Secondary$ True only marks a repeated rules-text line (Hushbringer's second static carries the same
        // Description$; Gandalf the White repeats the leaving half); it changes nothing about what the static does.
        if (key == QLatin1String("Secondary") && value.trimmed() == QLatin1String("True")) {
            continue;
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }

    const QString validMode = ability.param(QStringLiteral("ValidMode")).trimmed();
    for (const QString &part : validMode.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        result.modes.append(part.trimmed());
    }
    // ValidZone$: the trigger's host must sit there; a battlefield permanent is all the offer path sources.
    const QString validZone = ability.param(QStringLiteral("ValidZone")).trimmed();
    if (!validZone.isEmpty() && validZone != QLatin1String("Battlefield")) {
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidZone")));
    }

    auto readZones = [&](const QString &key, QStringList &out) {
        if (!ability.has(key)) {
            return;
        }
        for (const QString &part : ability.param(key).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString name = part.trimmed();
            if (name == QLatin1String("Any")) {
                continue; // no filter
            }
            const QString zone = serverZoneName(name);
            if (zone.isEmpty()) {
                result.reasons.append(QStringLiteral("zone:") + name);
            } else {
                out.append(zone);
            }
        }
    };
    readZones(QStringLiteral("Origin"), result.originZones);
    readZones(QStringLiteral("Destination"), result.destinationZones);

    if (disable) {
        // DisableTriggers: only the entering and dying zone-change forms are suppressed by the server. A leaving
        // form with no Destination$ stays manual (the disabler can't tell which leaves it covers).
        bool zoneModes = !result.modes.isEmpty();
        for (const QString &mode : result.modes) {
            zoneModes = zoneModes && (mode == QLatin1String("ChangesZone") || mode == QLatin1String("ChangesZoneAll"));
        }
        const bool enters = result.originZones.isEmpty() && result.destinationZones == QStringList{"table"};
        const bool dies = result.originZones == QStringList{"table"} && result.destinationZones == QStringList{"grave"};
        if (!zoneModes || (!enters && !dies)) {
            result.reasons.append(QStringLiteral("mode:") +
                                  (validMode.isEmpty() ? QStringLiteral("(none)") : validMode));
        }
        result.cause = Cause::Moved;
    } else if (result.modes.isEmpty()) {
        // No ValidMode$: every triggered ability of the covered permanent.
        result.cause = Cause::None;
        for (const char *key : {"ValidCause", "ValidPlayer", "ValidActivator", "Origin", "Destination"}) {
            if (ability.has(QLatin1String(key))) {
                result.reasons.append(
                    attributedParamReason(ability.api, QStringLiteral("param:") + QLatin1String(key)));
            }
        }
    } else {
        std::optional<Cause> cause;
        for (const QString &mode : result.modes) {
            const std::optional<Cause> found = causeForMode(mode);
            if (!found) {
                result.reasons.append(QStringLiteral("mode:") + mode);
                continue;
            }
            if (cause && *cause != *found) {
                result.reasons.append(QStringLiteral("mode:mixed"));
            }
            cause = found;
        }
        result.cause = cause.value_or(Cause::None);
        if (result.cause != Cause::Moved) {
            for (const char *key : {"Origin", "Destination"}) {
                if (ability.has(QLatin1String(key))) {
                    result.reasons.append(
                        attributedParamReason(ability.api, QStringLiteral("param:") + QLatin1String(key)));
                }
            }
        }
    }

    // ValidCause$: judged against a cause card where the mode has one.
    const QString cause = ability.param(QStringLiteral("ValidCause")).trimmed();
    result.validCause = ValidSelector::parse(cause);
    if (result.cause == Cause::None || result.cause == Cause::Player) {
        if (!cause.isEmpty()) {
            result.reasons.append(QStringLiteral("valid:ValidCause.") + cause);
        }
    } else if (!cause.isEmpty() && !result.validCause.isSupported()) {
        result.reasons.append(QStringLiteral("valid:ValidCause.") + cause);
    }

    // ValidPlayer$ (LifeGained) and ValidActivator$ (SpellCast), as Forge reads them for those modes only.
    const QString player = ability.param(QStringLiteral("ValidPlayer")).trimmed();
    if (!player.isEmpty()) {
        result.validPlayer = ValidSelector::parsePlayerWord(player);
        if (result.cause != Cause::Player || result.validPlayer == ValidSelector::PlayerWord::None) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidPlayer")));
        }
    }
    const QString activator = ability.param(QStringLiteral("ValidActivator")).trimmed();
    if (!activator.isEmpty()) {
        result.validActivator = ValidSelector::parsePlayerWord(activator);
        if (result.cause != Cause::Spell || result.validActivator == ValidSelector::PlayerWord::None) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidActivator")));
        }
    }

    QString card = ability.param(QStringLiteral("ValidCard")).trimmed();
    if (disable) {
        if (card.isEmpty()) {
            card = QStringLiteral("Card"); // no ValidCard$: every permanent's abilities
        }
        // The disabled ability belongs to a permanent on the battlefield: a watcher is one of those, so the
        // property needs no judging (a card that left the battlefield is excluded where the offers are built).
        static const QString inZone = QStringLiteral("+inZoneBattlefield");
        if (card.endsWith(inZone)) {
            card.chop(inZone.size());
            result.watcherOnBattlefield = true;
        }
    }
    result.validCard = ValidSelector::parse(card);
    if (card.isEmpty() || !result.validCard.isSupported()) {
        result.reasons.append(QStringLiteral("valid:ValidCard.") + card);
    }

    result.condition = StaticCondition::parseParams(ability);
    if (result.condition.conditional && !result.condition.isSupported()) {
        for (const QString &reason : result.condition.reasons) {
            result.reasons.append(QStringLiteral("condition:") + reason);
        }
    }
    return result;
}

} // namespace rules
