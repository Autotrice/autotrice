// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Connive (CR 701.50): the support side. The resolve side is game/effects/connive_handler.cpp in the network library.
//
// "Draw a card, then discard a card. If you discarded a nonland card, put a +1/+1 counter on this creature." The
// conniving creature is the ability's own permanent, Defined$, or one chosen target (ValidTgts$, up to one when
// TargetMin$ is 0). ConniveNum$ N draws N, discards N and puts one counter per nonland card discarded; N is a number
// of at least 1 or an amount the server works out when it resolves (`X`, `Count$...`).

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// True when ConniveNum$ is not a plain number but an amount that reads nothing the effect context lacks.
bool isComputedNum(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    bool isInteger = false;
    ability.param(QStringLiteral("ConniveNum")).trimmed().toInt(&isInteger);
    if (isInteger || !svars) {
        return false;
    }
    const CountExpr num = CountExpr::parseAmount(ability.param(QStringLiteral("ConniveNum")), *svars);
    return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() && !num.usesTriggerDamageAmount() &&
           !num.usesTriggerAmount() && !num.usesTriggeredCard();
}

QStringList checkConnive(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined", "ConniveNum"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ConniveNum")) && !isComputedNum(ability, svars)) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("ConniveNum")).trimmed().toInt(&ok);
        if (ok && amount < 1) {
            reasons.append(QStringLiteral("param:Connive.ConniveNum"));
        } else if (!ok) {
            // The support pass re-judges this with the face's SVars and the trigger's scope (a damage amount the
            // trigger carries is readable; the server's amountOf reads it when the connive resolves).
            reasons.append(QStringLiteral("expr:Connive.ConniveNum"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

// Recruit: its controller draws, discards, and makes a 1/1 white Human Soldier if the discard was a nonland card. No
// parameter is read, so a target, Defined$ (another player recruiting) or any other parameter stays manual.
QStringList checkRecruit(const ScriptAbility &ability, bool playerChosen)
{
    return checkLinkParams(ability, {}, playerChosen);
}

} // namespace

void registerConniveChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkConnive(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkConnive;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Connive"), check);
    EffectCheck recruit;
    recruit.check = checkRecruit;
    recruit.changesBoard = true;
    recruit.changesHand = true;
    registry.add(QStringLiteral("Recruit"), recruit);
}

} // namespace rules
