// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "optional_attack_cost.h"

#include <QSet>

namespace rules
{

OptionalAttackCost OptionalAttackCost::parse(const ScriptAbility &ability)
{
    OptionalAttackCost result;
    if (!ability.isValid() || ability.kind != QLatin1String("Mode") || ability.api != QLatin1String("OptionalAttackCost")) {
        return result;
    }
    result.present = true;
    static const QSet<QString> allowed = {"ValidCard", "Trigger", "Cost", "Description"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (StaticCondition::isGateKey(key)) {
            continue; // the gate is read below (the server judges it before offering)
        }
        const QString reason = QStringLiteral("param:OptionalAttackCost.") + key;
        if (!allowed.contains(key) && !result.reasons.contains(reason)) {
            result.reasons.append(reason);
        }
    }
    // OPT-ATTACK-COST: an `IsPresent$` / `Condition$` / `CheckSVar$` gate is kept only when the shared condition
    // parser can read it; an unread one keeps the stable per-key reason.
    result.condition = StaticCondition::parseParams(ability);
    if (result.condition.conditional && !result.condition.isSupported()) {
        for (const auto &[key, value] : ability.params) {
            Q_UNUSED(value);
            const QString reason = QStringLiteral("param:OptionalAttackCost.") + key;
            if (StaticCondition::isGateKey(key) && !result.reasons.contains(reason)) {
                result.reasons.append(reason);
            }
        }
    }
    if (ability.param(QStringLiteral("ValidCard")).trimmed() != QLatin1String("Card.Self")) {
        result.reasons.append(QStringLiteral("valid:OptionalAttackCost.ValidCard"));
    }
    const QString costText = ability.param(QStringLiteral("Cost")).trimmed();
    if (costText == QLatin1String("Enlist")) {
        result.enlist = true;
    } else if (costText != QLatin1String("Exert<1/CARDNAME>")) {
        result.reasons.append(QStringLiteral("cost:OptionalAttackCost"));
    }
    result.triggerSvar = ability.param(QStringLiteral("Trigger")).trimmed();
    return result;
}

ScriptAbility OptionalAttackCost::resolveLink() const
{
    QString text = enlist ? QStringLiteral("DB$ AttackEnlist") : QStringLiteral("DB$ AttackExert");
    if (!triggerSvar.isEmpty()) {
        text += QStringLiteral(" | SubAbility$ ") + triggerSvar;
    }
    return ScriptAbility::parse(text);
}

} // namespace rules
