// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ ManaExpend (CR 700.14): a player paid a cost to cast a spell and the mana they spent this turn to cast spells
// went from strictly less than Amount$ N to at least N. Player$ filters who spent the mana (You / Opponent / any);
// TriggerZones$ Battlefield / Graveyard / Command and the central intervening-if gate are supported.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseManaExpend(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::ManaExpend;
    eventparams::checkParams(trigger, spec, QStringLiteral("ManaExpend"),
                             {"Amount", "Player", "Execute", "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:ManaExpend.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:ManaExpend.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("Player")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:ManaExpend.Player"));
    }
    bool ok = false;
    const int amount = trigger.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
    if (ok && amount > 0) {
        spec.expendAmount = amount;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:ManaExpend.Amount"));
    }
}

bool manaExpendMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.subjectIsController) {
        return false;
    }
    return spec.expendAmount > 0 && context.expendBefore < spec.expendAmount &&
           context.expendAfter >= spec.expendAmount;
}

} // namespace

void registerManaExpendTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("ManaExpend");
    mode.apis = {QStringLiteral("ManaExpend")};
    mode.parse = parseManaExpend;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::ManaExpend;
    rule.matches = manaExpendMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When you expend mana.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
