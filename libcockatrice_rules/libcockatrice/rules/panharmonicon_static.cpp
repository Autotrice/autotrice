// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "panharmonicon_static.h"

#include "script_support.h"

#include <QHash>
#include <QRegularExpression>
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
        {QStringLiteral("SpellCopy"), Cause::Spell},
        {QStringLiteral("Drawn"), Cause::None},
        {QStringLiteral("LifeGained"), Cause::Player},
        {QStringLiteral("BecomesTarget"), Cause::Target},
        {QStringLiteral("BecomesTargetOnce"), Cause::Target},
        {QStringLiteral("DamageDone"), Cause::Damage},
        {QStringLiteral("DamageDoneOnce"), Cause::Damage},
        {QStringLiteral("DamageDealtOnce"), Cause::Damage},
        {QStringLiteral("DamageAll"), Cause::Damage},
        {QStringLiteral("Discarded"), Cause::Subject},
        {QStringLiteral("DiscardedAll"), Cause::Subject},
        {QStringLiteral("Sacrificed"), Cause::Subject},
        {QStringLiteral("CounterAdded"), Cause::Subject},
        {QStringLiteral("CounterAddedOnce"), Cause::Subject},
        {QStringLiteral("CounterRemoved"), Cause::Subject},
        {QStringLiteral("CounterRemovedOnce"), Cause::Subject},
        {QStringLiteral("TurnFaceUp"), Cause::Subject},
        {QStringLiteral("RoomEntered"), Cause::Room},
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

    static const QSet<QString> allowed = {"ValidMode",   "ValidCard",      "ValidCause",  "Destination", "Origin",
                                          "ValidPlayer", "ValidActivator", "ValidZone",   "ValidSource", "ValidTarget",
                                          "ValidTurned", "ValidTrigger",   "CombatDamage"};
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

    // ValidZone$: where the watcher may sit. The offer path watches the battlefield, permanents that just left it,
    // and cards in the command, graveyard and exile zones and on the stack; a zone it never watches stays manual.
    static const QSet<QString> watchableZones = {QStringLiteral("table"), QStringLiteral("stack"),
                                                 QStringLiteral("command"), QStringLiteral("grave"),
                                                 QStringLiteral("rfg")};
    const QString validZone = ability.param(QStringLiteral("ValidZone")).trimmed();
    for (const QString &part : validZone.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = part.trimmed();
        if (name == QLatin1String("Any")) {
            continue; // no filter
        }
        const QString zone = serverZoneName(name);
        if (zone.isEmpty() || !watchableZones.contains(zone)) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidZone")));
        } else if (!result.validZones.contains(zone)) {
            result.validZones.append(zone);
        }
    }

    // ValidTrigger$ (DisableTriggers): the trigger kind the line silences. The server names a Ward trigger, so any
    // other kind stays manual.
    const QString validTrigger = ability.param(QStringLiteral("ValidTrigger")).trimmed();
    for (const QString &part : validTrigger.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString kind = part.trimmed();
        if (!disable || kind != QLatin1String("Triggered.Ward")) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidTrigger")));
        } else if (!result.validTrigger.contains(kind)) {
            result.validTrigger.append(kind);
        }
    }

    if (disable) {
        if (!result.validTrigger.isEmpty()) {
            // A trigger-kind disabler (Ward): the Ward offers of a matching permanent are the ones it drops, so
            // ValidMode$ is not read beside it.
            if (!result.modes.isEmpty()) {
                result.reasons.append(QStringLiteral("mode:") + validMode);
            }
            result.cause = Cause::None;
        } else {
            // DisableTriggers: only the entering and dying zone-change forms are suppressed by the server. A leaving
            // form with no Destination$ stays manual (the disabler can't tell which leaves it covers).
            bool zoneModes = !result.modes.isEmpty();
            for (const QString &mode : result.modes) {
                zoneModes =
                    zoneModes && (mode == QLatin1String("ChangesZone") || mode == QLatin1String("ChangesZoneAll"));
            }
            const bool enters = result.originZones.isEmpty() && result.destinationZones == QStringList{"table"};
            const bool dies =
                result.originZones == QStringList{"table"} && result.destinationZones == QStringList{"grave"};
            if (!zoneModes || (!enters && !dies)) {
                result.reasons.append(QStringLiteral("mode:") +
                                      (validMode.isEmpty() ? QStringLiteral("(none)") : validMode));
            }
            result.cause = Cause::Moved;
        }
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

    // ValidSource$ / ValidTarget$ / CombatDamage$: the damage event's source, damaged thing and combat flag.
    // ValidTarget$ is also the BecomesTarget event's target.
    const QString source = ability.param(QStringLiteral("ValidSource")).trimmed();
    if (!source.isEmpty()) {
        result.validSource = ValidSelector::parse(source);
        if (result.cause != Cause::Damage || !result.validSource.isSupported()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidSource")));
        }
    }
    const QString target = ability.param(QStringLiteral("ValidTarget")).trimmed();
    if (!target.isEmpty()) {
        result.validTarget = ValidSelector::parse(target);
        // A player target (`ValidTarget$ Player`) is a player word, not a card selector.
        const bool playerTarget = ValidSelector::parsePlayerWord(target) != ValidSelector::PlayerWord::None;
        const bool targetMode = result.cause == Cause::Damage || result.cause == Cause::Target;
        if (!targetMode || !(result.validTarget.isSupported() || playerTarget)) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidTarget")));
        }
    }
    // RoomEntered: the room ability of a dungeon in the command zone; ValidCard$ judges the dungeon, so the watcher
    // zone must be the command zone and no cause card exists.
    if (result.cause == Cause::Room) {
        if (result.validZones != QStringList{"command"}) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidZone")));
        }
        if (!cause.isEmpty()) {
            result.reasons.append(QStringLiteral("valid:ValidCause.") + cause);
        }
    }
    if (ability.has(QStringLiteral("CombatDamage"))) {
        const QString combat = ability.param(QStringLiteral("CombatDamage")).trimmed();
        if (result.cause == Cause::Damage && combat.compare(QLatin1String("True"), Qt::CaseInsensitive) == 0) {
            result.combatDamageOnly = true;
        } else {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:CombatDamage")));
        }
    }
    // ValidTurned$: the card a TurnFaceUp event turned face up.
    const QString turned = ability.param(QStringLiteral("ValidTurned")).trimmed();
    if (!turned.isEmpty()) {
        result.validTurned = ValidSelector::parse(turned);
        if (!result.modes.contains(QStringLiteral("TurnFaceUp")) || !result.validTurned.isSupported()) {
            result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:ValidTurned")));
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
    static const QRegularExpression rememberedWord(QStringLiteral("[.+]IsRemembered\\b"));
    if (!disable && card.contains(rememberedWord)) {
        result.watcherRemembered = true;
        // `Card.IsRemembered+Trait` is `Card.Trait`: the first trait follows a dot, the rest a plus.
        static const QRegularExpression leadingWord(QStringLiteral("\\.IsRemembered\\+"));
        card.replace(leadingWord, QStringLiteral("."));
        card.remove(rememberedWord);
    }
    result.validCard = ValidSelector::parse(card);
    if (card.isEmpty() || !result.validCard.isSupported()) {
        result.reasons.append(QStringLiteral("valid:ValidCard.") + card);
    }

    result.condition = StaticCondition::parseParams(ability);
    if (result.cause == Cause::Room && result.condition.conditional) {
        result.reasons.append(QStringLiteral("condition:RoomEntered"));
    }
    if (result.condition.conditional && !result.condition.isSupported()) {
        for (const QString &reason : result.condition.reasons) {
            result.reasons.append(QStringLiteral("condition:") + reason);
        }
    }
    return result;
}

} // namespace rules
