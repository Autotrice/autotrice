// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Explore (CR 701.44): the support side. The resolve side is game/effects/explore_handler.cpp in the network library.
//
// The creature explores Num$ times (1 when absent; an integer or a CountExpr amount), named by Defined$ (Self when
// absent). A creature chosen by a target (ValidTgts$, one target) explores too.

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkExplore(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined", "Num", "ValidTgts"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    // W23: a single targeted creature ("target creature you control explores"); players can't explore.
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (ability.has(QStringLiteral("Num"))) {
        const QString num = ability.param(QStringLiteral("Num")).trimmed();
        bool ok = false;
        const int n = num.toInt(&ok);
        if (ok ? n < 1
               : !(svars && CountExpr::parseAmount(num, *svars).isSupported() &&
                   !CountExpr::parseAmount(num, *svars).usesTarget())) {
            reasons.append(QStringLiteral("param:Explore.Num"));
        }
    }
    return reasons;
}

} // namespace

void registerExploreChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkExplore(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkExplore;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Explore"), check);
}

} // namespace rules
