// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Endure (CR 701.63): the support side. The resolve side is game/effects/endure_handler.cpp in the network library.
//
// "This creature endures N": put N +1/+1 counters on it or create an N/N white Spirit creature token, the controller's
// choice. The creature is the ability's own permanent or Defined$; N is an integer or an SVar count (Num$).

#include "../chain_reads.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

void checkEndure(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    static const QSet<QString> allowed = {"Num", "Defined"};
    // Endure reads `Defined$ TriggeredCard[LKICopy]` from the offer's record when this trigger's event fills it.
    const bool triggeredCardOk =
        context.scope && context.trigger().readsTriggeredCard() && !ability.has(QStringLiteral("ValidTgts")) &&
        DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind == DefinedSpec::Triggered;
    const ScriptAbility checked = triggeredCardOk ? withoutParams(ability, {"Defined"}) : ability;
    QStringList reasons = checkLinkParams(checked, allowed, context.playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Endure"));
    }
    out.refuse(reasons);
}

} // namespace

void registerEndureChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkEndure;
    check.changesBoard = true;
    registry.add(QStringLiteral("Endure"), check);
}

} // namespace rules
