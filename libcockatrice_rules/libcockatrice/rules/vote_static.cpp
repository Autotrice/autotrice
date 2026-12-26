// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "vote_static.h"

#include "script_support.h"
#include "static_condition.h"

#include <QSet>

namespace rules
{

VoteStatic VoteStatic::parse(const ScriptAbility &ability)
{
    VoteStatic result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        !(ability.has(QStringLiteral("AdditionalVote")) || ability.has(QStringLiteral("AdditionalOptionalVote")))) {
        return result;
    }
    result.present = true;
    for (const QString &key : {QStringLiteral("AdditionalVote"), QStringLiteral("AdditionalOptionalVote")}) {
        if (!ability.has(key)) {
            continue;
        }
        bool ok = false;
        const int number = ability.param(key).trimmed().toInt(&ok);
        if (!ok || number < 1) {
            result.reasons.append(QStringLiteral("static-param:Continuous.") + key);
        } else if (key == QLatin1String("AdditionalVote")) {
            result.extraVotes = number;
        } else {
            result.optionalVotes = number;
        }
    }
    static const QSet<QString> allowed = {"Affected", "EffectZone", "AdditionalVote", "AdditionalOptionalVote"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key)) {
            continue;
        }
        // Includes any gate: it is not read.
        result.reasons.append(QStringLiteral("static-param:Continuous.") + key);
    }
    staticZoneOk(ability, {QStringLiteral("Battlefield")}, result.reasons);
    if (ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("You")) {
        result.reasons.append(QStringLiteral("affected:") + ability.param(QStringLiteral("Affected")).trimmed());
    }
    return result;
}

} // namespace rules
