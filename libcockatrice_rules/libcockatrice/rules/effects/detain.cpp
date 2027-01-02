// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Detain (CR 701.35): the support side. The resolve side is game/effects/detain_handler.cpp in the network library.
//
// "Until your next turn, that permanent can't attack or block and its activated abilities can't be activated."
// Supported: the targets (ValidTgts$, one or several, up to N with TargetMin$/TargetMax$) or a Defined$ subject
// (Self, Targeted, Valid <selector>...). Player targets and every other parameter are refused with their own reason.

#include "../check_context.h"
#include "../effect_registry.h"
#include "detain_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

DetainSpec DetainSpec::parse(const ScriptAbility &ability)
{
    DetainSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    spec.defined = DefinedSpec::parse(defined.isEmpty() ? QStringLiteral("Self") : defined);
    return spec;
}

std::shared_ptr<const DetainSpec> DetainSpec::cached(const ScriptAbility &link)
{
    return detail::cachedLinkSpec<DetainSpec>(link, &DetainSpec::parse);
}

namespace
{

QStringList checkDetain(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    const std::shared_ptr<const DetainSpec> spec = DetainSpec::cached(ability);
    if (spec->hasValidTgts && spec->validTgts.players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

} // namespace

void registerDetainChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkDetain);
    check.changesBoard = false;
    registry.add(QStringLiteral("Detain"), check);
}

} // namespace rules
