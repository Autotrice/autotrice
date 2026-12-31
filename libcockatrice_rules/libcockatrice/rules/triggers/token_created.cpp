// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ TokenCreated / Mode$ TokenCreatedOnce: one or more token permanents were created on a battlefield.
// TokenCreated fires once per created token; TokenCreatedOnce fires once per batch of tokens created together by one
// player (`Once::PerTokenBatch`), with optional `OnlyFirst$ You / Opponent` restricting to the player's first token
// creation of the turn. ValidPlayer$ filters the creating player; ValidToken$ filters each created token (defaults to
// Card, any token). TriggerZones$ Battlefield / Graveyard / Command and the central intervening-if gate are supported.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseTokenCreatedKind(const ScriptAbility &trigger, TriggerSpec &spec, const QString &mode, bool once)
{
    spec.event = once ? TriggerSpec::Event::TokenCreatedOnce : TriggerSpec::Event::TokenCreated;
    QSet<QString> known = {"ValidPlayer", "ValidToken", "Execute", "TriggerZones", "OptionalDecider"};
    if (once) {
        known.insert(QStringLiteral("OnlyFirst"));
    }
    eventparams::checkParams(trigger, spec, mode, known);
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported,
               RefusalReason::fromLegacy(QStringLiteral("trigger-param:") + mode + QStringLiteral(".TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:") + mode + QStringLiteral(".ValidPlayer"));
    }
    if (once && trigger.has(QStringLiteral("OnlyFirst"))) {
        TriggerSpec::PlayerFilter onlyFirstPlayer = TriggerSpec::PlayerFilter::Any;
        if (!eventparams::playerFilter(trigger.param(QStringLiteral("OnlyFirst")), onlyFirstPlayer) ||
            onlyFirstPlayer == TriggerSpec::PlayerFilter::Any) {
            spec.unsupported.append(QStringLiteral("trigger-param:TokenCreatedOnce.OnlyFirst"));
        } else if (trigger.has(QStringLiteral("ValidPlayer")) && spec.player != onlyFirstPlayer) {
            spec.unsupported.append(QStringLiteral("trigger-param:TokenCreatedOnce.OnlyFirst"));
        } else {
            spec.player = onlyFirstPlayer;
            spec.onlyFirstToken = true;
        }
    }
    const QString valid = trigger.param(QStringLiteral("ValidToken")).trimmed();
    spec.validCard =
        eventparams::cardSelector(valid.isEmpty() ? QStringLiteral("Card") : valid, spec, QStringLiteral("ValidToken"));
}

void parseTokenCreated(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseTokenCreatedKind(trigger, spec, QStringLiteral("TokenCreated"), false);
}

void parseTokenCreatedOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    parseTokenCreatedKind(trigger, spec, QStringLiteral("TokenCreatedOnce"), true);
}

bool tokenCreatedMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.subjectIsController) {
        return false;
    }
    if (spec.onlyFirstToken && !context.firstTokenBatch) {
        return false;
    }
    return spec.validCard.matches(context.facts) == Match::Yes;
}

} // namespace

void registerTokenCreatedTriggers(TriggerModeRegistry &registry)
{
    TriggerMode created;
    created.name = QStringLiteral("TokenCreated");
    created.apis = {QStringLiteral("TokenCreated")};
    created.parse = parseTokenCreated;
    created.checksChain = true;
    TriggerEventRule createdRule;
    createdRule.event = TriggerSpec::Event::TokenCreated;
    createdRule.matches = tokenCreatedMatches;
    createdRule.defaultText = QStringLiteral("When a token is created.");
    created.events.append(createdRule);
    registry.add(created);

    TriggerMode once;
    once.name = QStringLiteral("TokenCreatedOnce");
    once.apis = {QStringLiteral("TokenCreatedOnce")};
    once.parse = parseTokenCreatedOnce;
    once.checksChain = true;
    TriggerEventRule onceRule;
    onceRule.event = TriggerSpec::Event::TokenCreatedOnce;
    onceRule.matches = tokenCreatedMatches;
    onceRule.once = TriggerEventRule::Once::PerTokenBatch;
    onceRule.defaultText = QStringLiteral("When one or more tokens are created.");
    once.events.append(onceRule);
    registry.add(once);
}

} // namespace rules
