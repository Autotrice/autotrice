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

QStringList checkEndure(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Num", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:Endure"));
    }
    return reasons;
}

} // namespace

namespace
{
/// The triggering card, which only the offer's record names.
void triggeredCardInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    // DR2d: Connive / Endure read `Defined$ TriggeredCard[LKICopy]` from the offer's record. The family check ran
    // without the trigger, so it refused the form; it stands when this trigger's event fills the triggering card.
    if (context.trigger().readsTriggeredCard() && !ability.has(QStringLiteral("ValidTgts")) &&
        DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).kind == DefinedSpec::Triggered) {
        out.settle(RefusalReason::defined(ability.api, ability.param(QStringLiteral("Defined")).trimmed()));
    }
}
} // namespace

void registerEndureChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkEndure), triggeredCardInContext);
    check.changesBoard = true;
    registry.add(QStringLiteral("Endure"), check);
}

} // namespace rules
