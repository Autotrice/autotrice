// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Proliferate: the support side. The resolve side is game/effects/proliferate_handler.cpp in the network library.

#include "../count_expr.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

/// An Amount$ the handler can work out from the board alone: this family can't see a trigger or a target.
bool amountIsKnown(const QString &value, const QMap<QString, QString> *svars)
{
    bool integer = false;
    const int fixed = value.toInt(&integer);
    if (integer) {
        return fixed >= 1;
    }
    if (!svars) {
        return false;
    }
    const CountExpr expr = CountExpr::parseAmount(value, *svars);
    return expr.isSupported() && !expr.usesTarget() && !expr.usesTriggerRememberedCmc() &&
           !expr.usesTriggerLifeAmount() && !expr.usesTriggerDamageAmount() && !expr.usesTriggerAmount() &&
           !expr.usesTriggerStormCount() && !expr.usesTriggerAttackerCount() &&
           !expr.usesTriggerOpponentsAttackedCount() && !expr.usesTriggeredCard() && !expr.usesTriggeredSpell();
}

/// The caster picks the permanents and players; Amount$ repeats that. `RememberPut$ True` remembers the permanents that
/// got a counter for the later links. Conditions and anything else keep the link manual.
QStringList checkProliferate(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {QStringLiteral("Amount"), QStringLiteral("RememberPut")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("Amount"))) {
        const QString reason = QStringLiteral("expr:%1.Amount").arg(ability.api);
        reasons.removeAll(reason);
        if (!amountIsKnown(ability.param(QStringLiteral("Amount")).trimmed(), svars)) {
            reasons.append(reason);
        }
    }
    if (ability.has(QStringLiteral("RememberPut")) &&
        ability.param(QStringLiteral("RememberPut")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:%1.RememberPut").arg(ability.api));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    return reasons;
}

} // namespace

void registerProliferateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkProliferate(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkProliferate;
    check.changesBoard = true;
    registry.add(QStringLiteral("Proliferate"), check);
}

} // namespace rules
