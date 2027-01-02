// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Proliferate: the support side. The resolve side is game/effects/proliferate_handler.cpp in the network library.

#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../refusal_reason.h"
#include "effect_spec_cache.h"
#include "proliferate_spec.h"

namespace rules
{

ProliferateSpec ProliferateSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    ProliferateSpec spec;
    spec.hasAmount = ability.has(QStringLiteral("Amount"));
    if (spec.hasAmount) {
        spec.amountRaw = ability.param(QStringLiteral("Amount")).trimmed();
        bool integer = false;
        const int fixed = spec.amountRaw.toInt(&integer);
        if (integer) {
            spec.fixedAmount = fixed;
            spec.amountKnown = fixed >= 1;
        } else if (svars) {
            CountExpr expr = CountExpr::parseAmount(spec.amountRaw, *svars);
            spec.amountKnown = expr.isSupported() && !expr.usesTarget() && !expr.usesTriggerRememberedCmc() &&
                               !expr.usesTriggerLifeAmount() && !expr.usesTriggerDamageAmount() &&
                               !expr.usesTriggerAmount() && !expr.usesTriggerStormCount() &&
                               !expr.usesTriggerAttackerCount() && !expr.usesTriggerOpponentsAttackedCount() &&
                               !expr.usesTriggeredCard() && !expr.usesTriggeredSpell();
            spec.amountExpr = std::move(expr);
        } else {
            spec.amountKnown = false;
        }
    }
    spec.rememberPut = ability.flagState(QStringLiteral("RememberPut"));
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    return spec;
}

std::shared_ptr<const ProliferateSpec> ProliferateSpec::cached(const ScriptAbility &link,
                                                               const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<ProliferateSpec>(
        link, svars, false, [](const ScriptAbility &ability, const QMap<QString, QString> *map, bool) {
            return ProliferateSpec::parse(ability, map);
        });
}

namespace
{

/// The caster picks the permanents and players; Amount$ repeats that. `RememberPut$ True` remembers the permanents that
/// got a counter for the later links. Conditions and anything else keep the link manual.
QStringList checkProliferate(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {QStringLiteral("Amount"), QStringLiteral("RememberPut")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const ProliferateSpec> spec = ProliferateSpec::cached(ability, svars);
    if (spec->hasAmount) {
        const QString reason = QStringLiteral("expr:%1.Amount").arg(ability.api);
        settle(reasons, RefusalReason::fromLegacy(reason));
        if (!spec->amountKnown) {
            reasons.append(reason);
        }
    }
    if (spec->rememberPut == ScriptAbility::FlagState::Other) {
        reasons.append(QStringLiteral("param:%1.RememberPut").arg(ability.api));
    }
    if (spec->hasValidTgts) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    return reasons;
}

} // namespace

void registerProliferateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkProliferate);
    check.changesBoard = true;
    registry.add(QStringLiteral("Proliferate"), check);
}

} // namespace rules
