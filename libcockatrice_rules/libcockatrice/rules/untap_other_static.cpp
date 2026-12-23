// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "untap_other_static.h"

#include "keyword_grant.h"
#include "script_support.h"

#include <QSet>

namespace rules
{

UntapOtherStatic UntapOtherStatic::parse(const ScriptAbility &ability)
{
    UntapOtherStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") ||
        ability.api != QLatin1String("UntapOtherPlayer")) {
        return result;
    }
    result.present = true;

    static const QSet<QString> allowed = {"ValidCard", "ValidPlayer", "EffectZone"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key)) {
            continue; // the gate is read below
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }
    // UNTAP-OTHER-GATE: the untap step judges an `IsPresent$` / `CheckSVar$` gate on the board; a gate the shared
    // parser can't read keeps its stable per-key reason.
    result.condition = StaticCondition::parseParams(ability);
    if (result.condition.conditional && !result.condition.isSupported()) {
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            if (StaticCondition::isGateKey(key)) {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
    }

    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield")) {
        result.reasons.append(QStringLiteral("zone:") + zone);
    }

    const QString player = ability.param(QStringLiteral("ValidPlayer")).trimmed();
    if (player == QLatin1String("Opponent")) {
        result.opponentOnly = true;
    } else if (!player.isEmpty() && player != QLatin1String("Player")) {
        result.reasons.append(QStringLiteral("validPlayer:") + player);
    }

    const QString valid = ability.param(QStringLiteral("ValidCard")).trimmed();
    if (valid.isEmpty()) {
        result.reasons.append(QStringLiteral("valid:missing"));
    } else {
        result.valid = ValidSelector::parse(valid);
        for (const QString &part : result.valid.unsupported) {
            result.reasons.append(QStringLiteral("valid:") + part);
        }
    }
    return result;
}

bool isNoUntapHiddenKeyword(const QString &keyword)
{
    QString text = keyword.trimmed();
    if (text.startsWith(QLatin1String("HIDDEN "), Qt::CaseInsensitive)) {
        text = text.mid(7).trimmed();
    }
    return text == QLatin1String("This card doesn't untap during your next untap step.") ||
           text == QLatin1String("This card doesn't untap during your next untap step") ||
           text == QLatin1String("CARDNAME doesn't untap during your next untap step.");
}

UntapHoldStatic UntapHoldStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    UntapHoldStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous")) {
        return result;
    }
    const QString hidden = ability.param(QStringLiteral("AddHiddenKeyword")).trimmed();
    const bool hiddenHold = !hidden.isEmpty() && isNoUntapHiddenKeyword(hidden);
    const bool dontUntap = ability.has(QStringLiteral("DontUntap")) &&
                           ability.param(QStringLiteral("DontUntap")).trimmed() == QLatin1String("True");
    if (!hiddenHold && !dontUntap) {
        return result;
    }
    result.present = true;

    static const QSet<QString> allowed = {"Affected",         "AffectedDefined", "AffectedZone", "EffectZone",
                                          "AddHiddenKeyword", "DontUntap",       "Description"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key)) {
            continue;
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }
    if (ability.has(QStringLiteral("AddHiddenKeyword")) && !hiddenHold) {
        result.reasons.append(QStringLiteral("keyword:") + hidden);
    }

    const QString affectedZone = ability.param(QStringLiteral("AffectedZone"), QStringLiteral("Battlefield")).trimmed();
    if (affectedZone != QLatin1String("Battlefield")) {
        result.reasons.append(QStringLiteral("zone:") + affectedZone);
    }
    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
        result.reasons.append(QStringLiteral("zone:") + zone);
    }

    QStringList affectedReasons;
    const QString selector = continuousAffectedSelector(ability, affectedReasons);
    result.reasons.append(affectedReasons);
    if (selector.isEmpty()) {
        result.reasons.append(QStringLiteral("valid:missing"));
    } else {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.reasons.append(QStringLiteral("valid:") + part);
        }
    }

    result.condition = StaticCondition::parseParams(ability);
    result.reasons.append(result.condition.reasons);
    if (result.condition.conditional) {
        result.reasons.append(result.condition.unmeasurable(svars));
    }
    result.reasons.removeDuplicates();
    return result;
}

} // namespace rules
