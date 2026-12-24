// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "block_count_grant.h"

#include "keyword_grant.h"
#include "script_support.h"

#include <QSet>

namespace rules
{

BlockCountGrant BlockCountGrant::parse(const ScriptAbility &ability, const QMap<QString, QString> &svars)
{
    BlockCountGrant result;
    const bool hasAmount = ability.has(QStringLiteral("CanBlockAmount"));
    const bool hasAny = ability.has(QStringLiteral("CanBlockAny"));
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("Continuous") ||
        (!hasAmount && !hasAny)) {
        return result;
    }
    result.present = true;

    static const QSet<QString> allowed = {"Affected",       "AffectedDefined", "CanBlockAmount", "CanBlockAny",
                                          "AddKeyword",     "AddPower",        "AddToughness",   "AffectedZone",
                                          "EffectZone",     "CheckSVar",       "SVarCompare",    "IsPresent",
                                          "PresentCompare", "PresentZone",     "Condition"};
    for (const auto &param : ability.params) {
        if (!isIgnoredParam(param.first) && !allowed.contains(param.first)) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + param.first));
        }
    }
    for (const char *zoneKey : {"AffectedZone", "EffectZone"}) {
        const QString key = QLatin1String(zoneKey);
        if (ability.has(key) && ability.param(key).trimmed() != QLatin1String("Battlefield")) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (hasAny) {
        result.any = ability.param(QStringLiteral("CanBlockAny")).trimmed() == QLatin1String("True");
        if (!result.any) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:CanBlockAny")));
        }
    }
    if (hasAmount) {
        const QString raw = ability.param(QStringLiteral("CanBlockAmount")).trimmed();
        bool ok = false;
        result.extra = raw.toInt(&ok);
        if (ok && result.extra <= 0) {
            result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:CanBlockAmount")));
        } else if (!ok) {
            // `CanBlockAmount$ X`: a count of the board, read when the blockers are declared.
            result.extraExpr = CountExpr::parseAmount(raw, svars);
            if (!result.extraExpr.isSupported()) {
                result.unsupported.append(attributedParamReason(ability.api, QStringLiteral("param:CanBlockAmount")));
            }
        }
    }
    result.condition = StaticCondition::parse(ability);
    if (result.condition.conditional) {
        result.unsupported.append(result.condition.reasons);
        if (result.condition.isSupported()) {
            result.unsupported.append(result.condition.unmeasurable(svars));
        }
    }
    const QString selector = continuousAffectedSelector(ability, result.unsupported);
    if (!selector.isEmpty()) {
        result.affected = ValidSelector::parse(selector);
        for (const QString &part : result.affected.unsupported) {
            result.unsupported.append(QStringLiteral("valid:") + part);
        }
    }
    return result;
}

int BlockCountGrant::amount(const BoardView &board) const
{
    if (extraExpr.isSupported()) {
        return extraExpr.evaluate(board).value_or(0);
    }
    return extra;
}

} // namespace rules
