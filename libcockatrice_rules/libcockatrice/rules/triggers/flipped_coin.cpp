// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ FlippedCoin: a player flipped a coin (a resolved FlipCoin link, noted once per flip). ValidPlayer$ is who
// flipped; ValidResult$ Win / Lose narrows to the outcome of a called flip (the server's caller always calls heads, so
// heads wins; a flip with NoCall$ True has no winner and never satisfies Win or Lose). Without ValidResult$ every flip
// counts. Mode$ FlippedCoinOnce (a batch of flips) stays manual.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

void parseFlippedCoin(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::FlippedCoin;
    eventparams::checkParams(trigger, spec, QStringLiteral("FlippedCoin"),
                             {"ValidPlayer", "ValidResult", "Execute", "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:FlippedCoin.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:FlippedCoin.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:FlippedCoin.ValidPlayer"));
    }
    const QString result = trigger.param(QStringLiteral("ValidResult")).trimmed();
    if (result.isEmpty()) {
        spec.coinResult = TriggerSpec::CoinResult::Any;
    } else if (result == QLatin1String("Win")) {
        spec.coinResult = TriggerSpec::CoinResult::Win;
    } else if (result == QLatin1String("Lose")) {
        spec.coinResult = TriggerSpec::CoinResult::Lose;
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:FlippedCoin.ValidResult"));
    }
}

bool flippedCoinMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.subjectIsController) {
        return false;
    }
    switch (spec.coinResult) {
        case TriggerSpec::CoinResult::Any:
            return true;
        case TriggerSpec::CoinResult::Win:
            return context.rolledResult == 1;
        case TriggerSpec::CoinResult::Lose:
            return context.rolledResult == 2;
    }
    return false;
}

} // namespace

void registerFlippedCoinTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("FlippedCoin");
    mode.apis = {QStringLiteral("FlippedCoin")};
    mode.parse = parseFlippedCoin;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::FlippedCoin;
    rule.matches = flippedCoinMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player flips a coin.");
    mode.events.append(rule);
    registry.add(mode);

    // FlippedCoinOnce: one or more coins flipped together are one event to the trigger ("whenever you flip one or
    // more coins"). The server notes each flip of a command separately, so the offers are grouped once per watcher
    // within that command, exactly like the other batch modes (AttackerBlockedOnce, RolledDieOnce).
    TriggerMode once = mode;
    once.name = QStringLiteral("FlippedCoinOnce");
    once.apis = {QStringLiteral("FlippedCoinOnce")};
    once.events.first().once = TriggerEventRule::Once::PerWatcher;
    registry.add(once);
}

} // namespace rules
