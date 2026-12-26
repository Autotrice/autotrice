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
        !ability.has(QStringLiteral("AdditionalVote"))) {
        return result;
    }
    result.present = true;
    bool ok = false;
    const int number = ability.param(QStringLiteral("AdditionalVote")).trimmed().toInt(&ok);
    if (!ok || number < 1) {
        result.reasons.append(QStringLiteral("static-param:Continuous.AdditionalVote"));
    } else {
        result.extraVotes = number;
    }
    static const QSet<QString> allowed = {"Affected", "EffectZone", "AdditionalVote"};
    for (const auto &[key, value] : ability.params) {
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || allowed.contains(key)) {
            continue;
        }
        // Includes AdditionalOptionalVote (slice 681b) and any gate: neither is read yet.
        result.reasons.append(QStringLiteral("static-param:Continuous.") + key);
    }
    staticZoneOk(ability, {QStringLiteral("Battlefield")}, result.reasons);
    if (ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("You")) {
        result.reasons.append(QStringLiteral("affected:") + ability.param(QStringLiteral("Affected")).trimmed());
    }
    return result;
}

} // namespace rules
