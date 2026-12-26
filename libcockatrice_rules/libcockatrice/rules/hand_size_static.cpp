// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "hand_size_static.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

namespace
{

/// Reads an integer amount, or a count expression resolved through the face's svars. @p nonNegative keeps a
/// maximum hand size from going below zero by a literal; a dynamic amount can still count to zero. Records the
/// reason when neither form is usable.
void parseAmount(const QString &raw,
                 bool nonNegative,
                 const QMap<QString, QString> &svars,
                 int &value,
                 std::optional<CountExpr> &amount,
                 QStringList &reasons)
{
    bool ok = false;
    const int number = raw.toInt(&ok);
    if (ok && (!nonNegative || number >= 0)) {
        value = number;
        return;
    }
    if (!ok) {
        // A named svar (`X`) or inline Count$ text. The server evaluates it with the static's own card as the
        // source; an amount that needs a target or the library can't be worked out from a static.
        const CountExpr expr = CountExpr::parseAmount(raw, svars);
        if (expr.isSupported() && !expr.usesTarget() && !expr.usesLibraryCards()) {
            amount = expr;
            return;
        }
    }
    reasons.append(QStringLiteral("hand-size:amount.") + raw);
}

} // namespace

HandSizeStatic HandSizeStatic::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    HandSizeStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous")) {
        return result;
    }
    const bool hasSet = ability.has(QStringLiteral("SetMaxHandSize"));
    const bool hasRaise = ability.has(QStringLiteral("RaiseMaxHandSize"));
    if (!hasSet && !hasRaise) {
        return result;
    }
    if (hasSet && hasRaise) {
        result.kind = SetFixed;
        result.reasons.append(QStringLiteral("hand-size:both"));
        return result;
    }

    if (hasSet) {
        const QString raw = ability.param(QStringLiteral("SetMaxHandSize")).trimmed();
        if (raw == QLatin1String("Unlimited")) {
            result.kind = SetUnlimited;
        } else {
            result.kind = SetFixed;
            parseAmount(raw, true, svars, result.value, result.amount, result.reasons);
        }
    } else {
        const QString raw = ability.param(QStringLiteral("RaiseMaxHandSize")).trimmed();
        result.kind = Raise;
        parseAmount(raw, false, svars, result.value, result.amount, result.reasons);
    }

    static const QSet<QString> allowed = {"Affected", "EffectZone", "SetMaxHandSize", "RaiseMaxHandSize"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key) ||
            StaticCondition::isGateKey(key, ability)) {
            continue;
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }

    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.reasons.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.reasons.append(result.condition.unmeasurable(svars));
        }
    }

    // ZONE-WORDS: a hand-size static from the battlefield or the command zone (an emblem or effect) is read.
    staticZoneOk(ability, {QStringLiteral("Battlefield"), QStringLiteral("Command")}, result.reasons);

    const QString affected = ability.param(QStringLiteral("Affected")).trimmed();
    if (affected == QLatin1String("You")) {
        result.target = You;
    } else if (affected == QLatin1String("Player")) {
        result.target = Player;
    } else if (affected == QLatin1String("Opponent")) {
        result.target = Opponent;
    } else if (affected == QLatin1String("Player.Chosen")) {
        result.target = Chosen;
    } else {
        result.reasons.append(QStringLiteral("affected:") + affected);
    }

    return result;
}

} // namespace rules
