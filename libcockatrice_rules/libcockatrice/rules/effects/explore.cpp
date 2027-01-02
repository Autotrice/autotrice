// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Explore (CR 701.44): the support side. The resolve side is game/effects/explore_handler.cpp in the network library.
//
// The creature explores Num$ times (1 when absent; an integer or a CountExpr amount), named by Defined$ (Self when
// absent). A creature chosen by a target (ValidTgts$, one target) explores too.

#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "explore_spec.h"

namespace rules
{

ExploreSpec ExploreSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    ExploreSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.defined =
        DefinedSpec::parse(spec.hasDefined ? ability.param(QStringLiteral("Defined")) : QStringLiteral("Self"));
    spec.hasNum = ability.has(QStringLiteral("Num"));
    if (spec.hasNum) {
        spec.numRaw = ability.param(QStringLiteral("Num")).trimmed();
        bool ok = false;
        const int fixed = spec.numRaw.toInt(&ok);
        if (ok) {
            spec.fixedNum = fixed;
            spec.numKnown = fixed >= 1;
        } else if (svars) {
            CountExpr expr = CountExpr::parseAmount(spec.numRaw, *svars);
            spec.numKnown = expr.isSupported() && !expr.usesTarget();
            spec.numExpr = std::move(expr);
        } else {
            spec.numKnown = false;
        }
    }
    return spec;
}

std::shared_ptr<const ExploreSpec> ExploreSpec::cached(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<ExploreSpec>(
        link, svars, false, [](const ScriptAbility &ability, const QMap<QString, QString> *map, bool) {
            return ExploreSpec::parse(ability, map);
        });
}

namespace
{

QStringList checkExplore(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined", "Num", "ValidTgts"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const ExploreSpec> spec = ExploreSpec::cached(ability, svars);
    // A single targeted creature ("target creature you control explores"); players can't explore.
    if (spec->hasValidTgts && spec->validTgts.players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    if (spec->hasNum && !spec->numKnown) {
        reasons.append(QStringLiteral("param:Explore.Num"));
    }
    return reasons;
}

} // namespace

void registerExploreChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkExplore);
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Explore"), check);
}

} // namespace rules
