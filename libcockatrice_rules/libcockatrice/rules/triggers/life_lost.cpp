// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ LifeLost: a player's life total went down. Optional PlayerTurn$ / OpponentTurn$ checks whose turn it is;
// LifeAmount$ narrows to a literal amount lost. Conditions on the cause or limits keep the trigger manual.
// Mode$ LifeLostAll: one or more players lost life in one command; offered once (TriggerSpec::BatchScope::Watcher)
// and TriggerCount$LifeAmount is the life lost in all.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseLifeLost(const ScriptAbility &trigger, TriggerSpec &spec, bool all)
{
    spec.event = TriggerSpec::Event::LifeLost;
    if (all) {
        spec.batchScope = TriggerSpec::BatchScope::Watcher;
    }
    const QString mode = all ? QStringLiteral("LifeLostAll") : QStringLiteral("LifeLost");
    QSet<QString> allowed = {"ValidPlayer", "Execute",      "TriggerZones", "OptionalDecider",
                             "PlayerTurn",  "OpponentTurn", "LifeAmount"};
    if (!all) {
        allowed.insert(QStringLiteral("ValidCause")); // judged per loss; a LifeLostAll batch keeps it manual
    } else {
        allowed.insert(QStringLiteral("ValidAmountEach")); // each player's own loss, judged like LifeAmount$
    }
    eventparams::checkParams(trigger, spec, mode, allowed);
    if (!all) {
        eventparams::readValidCause(trigger, spec, mode);
    }
    if (!trigger.has(QStringLiteral("ValidPlayer")) ||
        !eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player, &spec.playerActive)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    const QString amountKey = trigger.has(QStringLiteral("ValidAmountEach")) ? QStringLiteral("ValidAmountEach")
                                                                             : QStringLiteral("LifeAmount");
    if (trigger.has(amountKey)) {
        // LifeAmount$ (LifeLostAll: ValidAmountEach$, each player's loss is its own event) <compare>: how much life was
        // lost, the amount the event carries. An SVar operand is not a number the event can settle, so it keeps the
        // reason.
        ConditionCompare compare;
        if (ConditionCompare::parse(trigger.param(amountKey).trimmed(), compare) && compare.operandSVar.isEmpty()) {
            spec.hasLifeAmount = true;
            spec.lifeAmount = compare;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QLatin1Char('.') + amountKey);
        }
    }
    eventparams::parseTurnFilter(trigger, spec, mode);
}

bool lifeLostMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if ((spec.turn == TriggerSpec::TurnFilter::YourTurn && !context.controllerIsTurnPlayer) ||
        (spec.turn == TriggerSpec::TurnFilter::OpponentTurn && context.controllerIsTurnPlayer)) {
        return false;
    }
    if (spec.validCauseSpellAbility) {
        // Only a LoseLife effect names its spell or ability; damage and other losses have no cause (never match).
        if (!context.sourceKnown) {
            return false;
        }
        if (spec.validCausePlayer != TriggerSpec::PlayerFilter::Any &&
            (spec.validCausePlayer == TriggerSpec::PlayerFilter::You) != context.sourceIsController) {
            return false;
        }
    }
    if (spec.hasLifeAmount && !spec.lifeAmount.test(context.lifeLostAmount, spec.lifeAmount.value)) {
        return false;
    }
    return eventparams::playerAccepts(spec.player, spec.playerActive, context.subjectIsController,
                                      context.subjectIsTurnPlayer);
}

} // namespace

void registerLifeLostTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("LifeLost");
    mode.apis = {QStringLiteral("LifeLost"), QStringLiteral("LifeLostAll")};
    mode.parse = [](const ScriptAbility &trigger, TriggerSpec &spec) {
        parseLifeLost(trigger, spec, trigger.api == QLatin1String("LifeLostAll"));
    };
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::LifeLost;
    rule.matches = lifeLostMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player loses life.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
