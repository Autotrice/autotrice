// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "hand_size_static.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

HandSizeStatic HandSizeStatic::parse(const ScriptAbility &ability)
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
            bool ok = false;
            const int n = raw.toInt(&ok);
            result.kind = SetFixed;
            if (ok && n >= 0) {
                result.value = n;
            } else {
                result.reasons.append(QStringLiteral("hand-size:amount.") + raw);
            }
        }
    } else {
        const QString raw = ability.param(QStringLiteral("RaiseMaxHandSize")).trimmed();
        bool ok = false;
        const int n = raw.toInt(&ok);
        result.kind = Raise;
        if (ok) {
            result.value = n;
        } else {
            result.reasons.append(QStringLiteral("hand-size:amount.") + raw);
        }
    }

    static const QSet<QString> allowed = {"Affected", "EffectZone", "SetMaxHandSize", "RaiseMaxHandSize"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key)) {
            continue;
        }
        result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
    }

    const QString zone = ability.param(QStringLiteral("EffectZone"), QStringLiteral("Battlefield")).trimmed();
    if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
        result.reasons.append(QStringLiteral("zone:") + zone);
    }

    const QString affected = ability.param(QStringLiteral("Affected")).trimmed();
    if (affected == QLatin1String("You")) {
        result.target = You;
    } else if (affected == QLatin1String("Player")) {
        result.target = Player;
    } else if (affected == QLatin1String("Opponent")) {
        result.target = Opponent;
    } else {
        result.reasons.append(QStringLiteral("affected:") + affected);
    }

    return result;
}

} // namespace rules
