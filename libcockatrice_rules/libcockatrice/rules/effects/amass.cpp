// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Amass: the support side. The resolve side is game/effects/amass_handler.cpp in the network library.

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../repeat_each.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// True when @p key is not a plain number but an amount the server works out when it resolves (`X`, `Count$...`)
/// that reads nothing the effect context lacks (a target or a trigger's amounts).
bool isComputedAmount(const ScriptAbility &ability, const QString &key, const QMap<QString, QString> *svars)
{
    bool isInteger = false;
    ability.param(key).trimmed().toInt(&isInteger);
    if (isInteger || !svars) {
        return false;
    }
    const CountExpr num = CountExpr::parseAmount(ability.param(key), *svars);
    return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() && !num.usesTriggerDamageAmount() &&
           !num.usesTriggerAmount() && !num.usesTriggeredCard();
}

/// `Amass` with a creature type (`Type$`) and a count (`Num$`, a number or an amount worked out at resolve time), for
/// the caster. `RememberAmass$ True` remembers the Army it amassed on, for a later link of the same resolve. Anything
/// else keeps it manual.
QStringList checkAmass(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    QSet<QString> allowed = {"Type", "Num"};
    // ACTING-PLAYER: `Defined$` names the player who amasses (Azog, Moria's Ruin: the destroyed creature's
    // controller). Only a form naming one player is read, and never beside this link's own `ValidTgts$`; the
    // server plans the amass for that player.
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (!defined.isEmpty() && !ability.has(QStringLiteral("ValidTgts")) &&
        PlayerSpec::parse(defined).namesOnePlayer()) {
        allowed.insert(QStringLiteral("Defined"));
    }
    if (ability.param(QStringLiteral("RememberAmass")).trimmed() == QLatin1String("True")) {
        allowed.insert(QStringLiteral("RememberAmass")); // only the True form is resolved
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    if (ability.param(QStringLiteral("Type")).trimmed().isEmpty()) {
        reasons.append(QStringLiteral("param:Amass.Type"));
    }
    if (ability.has(QStringLiteral("Num")) && !isComputedAmount(ability, QStringLiteral("Num"), svars)) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Num")).trimmed().toInt(&ok);
        if (!ok || amount < 1) {
            const QString reason = QStringLiteral("expr:%1.Num").arg(ability.api);
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    return reasons;
}

/// `Blight` (put N -1/-1 counters on a creature each named player controls): `Num$` (a number, or an amount worked out
/// at resolve time) and `Defined$ You` or `Defined$ Opponent`, or `ValidTgts$` naming one player ("target opponent
/// blights 2": that player chooses the creature). No other targets; the cost form is another thing.
QStringList checkBlight(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    const bool playerTarget = ability.has(QStringLiteral("ValidTgts")) && target.players != TargetSpec::None &&
                              !target.hasCards && target.isSupported() && !ability.has(QStringLiteral("Defined"));
    QSet<QString> allowed = {"Num", "Defined"};
    if (playerTarget) {
        allowed.insert(QStringLiteral("ValidTgts"));
    }
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ValidTgts")) && !playerTarget) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    // A Ward or Unless cost names the one payer as a remembered player (UnlessSpec::paymentLinks).
    if (!playerTarget && defined != QLatin1String("You") && defined != QLatin1String("Opponent") &&
        !isRememberedPlayer(defined)) {
        reasons.append(QStringLiteral("defined:%1").arg(ability.api));
    }
    if (!isComputedAmount(ability, QStringLiteral("Num"), svars)) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Num")).trimmed().toInt(&ok);
        if (!ok || amount < 1) {
            const QString reason = QStringLiteral("expr:%1.Num").arg(ability.api);
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    return reasons;
}

/// `Empower` (loyalty counters on the caster's token of a planeswalker type, made first if absent): `Type$` and `Num$`.
QStringList checkEmpower(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    QStringList reasons = checkAmass(ability, playerChosen, svars);
    for (QString &reason : reasons) {
        if (reason == QLatin1String("param:Amass.Type")) {
            reason = QStringLiteral("param:Empower.Type");
        }
    }
    return reasons;
}

} // namespace

void registerAmassChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAmass(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAmass;
    check.changesBoard = true;
    registry.add(QStringLiteral("Amass"), check);
    EffectCheck blight;
    blight.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkBlight(ability, playerChosen, nullptr);
    };
    blight.checkWithSvars = checkBlight;
    blight.changesBoard = true;
    registry.add(QStringLiteral("Blight"), blight);
    EffectCheck empower;
    empower.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEmpower(ability, playerChosen, nullptr);
    };
    empower.checkWithSvars = checkEmpower;
    empower.changesBoard = true;
    registry.add(QStringLiteral("Empower"), empower);
}

} // namespace rules
