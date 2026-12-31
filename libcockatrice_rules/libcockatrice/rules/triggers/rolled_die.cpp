// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mode$ RolledDie: a player rolled a die (a resolved RollDice link; a coin flip is not a die). ValidPlayer$ is who
// rolled; ValidResult$ narrows the number rolled ("4", "1,2", "GE4", "LE3", "EQ6", "GT4", "LT3"); Natural$ True is
// accepted because the server rolls no modifiers, so every result is natural. ValidSides$ N narrows to a die with N
// sides, Number$ N to the Nth die the player rolled this turn. A graveyard or command zone watcher judges a roll like
// a battlefield one. "Highest" is judged from the result and the sides; ValidSA$ and RolledToVisitAttractions$ are
// not tracked, so a trigger that reads them stays manual.
// Mode$ RolledDieOnce: a player rolled one or more dice together (one event per RollDice link, however many dice).
// Only ValidPlayer$ narrows it.

#include "../refusal_reason.h"
#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

bool parseResultTest(const QString &text, TriggerSpec::RollTest &out)
{
    QString rest = text.trimmed();
    TriggerSpec::RollTest::Op op = TriggerSpec::RollTest::Op::Eq;
    for (const auto &[prefix, which] :
         {std::pair{"GE", TriggerSpec::RollTest::Op::Ge}, std::pair{"LE", TriggerSpec::RollTest::Op::Le},
          std::pair{"GT", TriggerSpec::RollTest::Op::Gt}, std::pair{"LT", TriggerSpec::RollTest::Op::Lt},
          std::pair{"EQ", TriggerSpec::RollTest::Op::Eq}}) {
        if (rest.startsWith(QLatin1String(prefix))) {
            op = which;
            rest = rest.mid(2);
            break;
        }
    }
    bool ok = false;
    const int value = rest.toInt(&ok);
    if (!ok || value < 1) {
        return false;
    }
    out.op = op;
    out.value = value;
    return true;
}

void parseRolledDie(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::RolledDie;
    eventparams::checkParams(trigger, spec, QStringLiteral("RolledDie"),
                             {"ValidPlayer", "ValidResult", "ValidSides", "Natural", "Number", "Execute",
                              "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:RolledDie.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.ValidPlayer"));
    }
    if (trigger.has(QStringLiteral("ValidSides"))) {
        bool ok = false;
        const int sides = trigger.param(QStringLiteral("ValidSides")).trimmed().toInt(&ok);
        if (ok && sides >= 2) {
            spec.rolledSides = sides;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.ValidSides"));
        }
    }
    if (trigger.has(QStringLiteral("Number"))) {
        // Number$ N: the Nth die this player rolled this turn (the server counts them). A non-literal stays manual.
        bool ok = false;
        const int number = trigger.param(QStringLiteral("Number")).trimmed().toInt(&ok);
        if (ok && number > 0) {
            spec.rolledNumber = number;
        } else {
            spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.Number"));
        }
    }
    const QString natural = trigger.param(QStringLiteral("Natural")).trimmed();
    if (!natural.isEmpty() && natural != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.Natural"));
    }
    const QString results = trigger.param(QStringLiteral("ValidResult")).trimmed();
    if (!results.isEmpty()) {
        for (const QString &part : results.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            // Highest: the die's top face, judged with the result and the sides the event carries.
            if (part.trimmed() == QLatin1String("Highest")) {
                spec.rolledHighest = true;
                continue;
            }
            TriggerSpec::RollTest test;
            if (!parseResultTest(part, test)) {
                spec.rolledResults.clear();
                spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.ValidResult"));
                return;
            }
            spec.rolledResults.append(test);
        }
    }
}

void parseRolledDieOnce(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::RolledDieOnce;
    eventparams::checkParams(trigger, spec, QStringLiteral("RolledDieOnce"),
                             {"ValidPlayer", "Execute", "TriggerZones", "OptionalDecider"});
    if (eventparams::watchZonesSupported(trigger.param(QStringLiteral("TriggerZones")))) {
        settle(spec.unsupported, RefusalReason::fromLegacy(QStringLiteral("trigger-param:RolledDieOnce.TriggerZones")));
    } else {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDieOnce.TriggerZones"));
    }
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDieOnce.ValidPlayer"));
    }
}

bool rolledDieOnceMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    return spec.player == TriggerSpec::PlayerFilter::Any ||
           (spec.player == TriggerSpec::PlayerFilter::You) == context.subjectIsController;
}

bool rolledDieMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.subjectIsController) {
        return false;
    }
    if (spec.rolledSides > 0 && context.rolledSides != spec.rolledSides) {
        return false;
    }
    // Number$ N: the Nth die this player rolled this turn. An uncounted roll (no history) never matches.
    if (spec.rolledNumber > 0 && context.rollNumber != spec.rolledNumber) {
        return false;
    }
    if (spec.rolledHighest && (context.rolledSides <= 0 || context.rolledResult != context.rolledSides)) {
        return false;
    }
    if (spec.rolledResults.isEmpty()) {
        return true;
    }
    if (context.rolledResult < 1) {
        return false; // unset (-1) result must not satisfy LE/LT filters
    }
    for (const TriggerSpec::RollTest &test : spec.rolledResults) {
        const int n = context.rolledResult;
        switch (test.op) {
            case TriggerSpec::RollTest::Op::Eq:
                if (n == test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Ge:
                if (n >= test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Le:
                if (n <= test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Gt:
                if (n > test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Lt:
                if (n < test.value) {
                    return true;
                }
                break;
        }
    }
    return false;
}

} // namespace

void registerRolledDieTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("RolledDie");
    mode.apis = {QStringLiteral("RolledDie")};
    mode.parse = parseRolledDie;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::RolledDie;
    rule.matches = rolledDieMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player rolls a die.");
    mode.events.append(rule);
    registry.add(mode);

    TriggerMode once;
    once.name = QStringLiteral("RolledDieOnce");
    once.apis = {QStringLiteral("RolledDieOnce")};
    once.parse = parseRolledDieOnce;
    once.checksChain = true;
    TriggerEventRule onceRule;
    onceRule.event = TriggerSpec::Event::RolledDieOnce;
    onceRule.matches = rolledDieOnceMatches;
    onceRule.subjectIsPlayer = true;
    onceRule.defaultText = QStringLiteral("When a player rolls one or more dice.");
    once.events.append(onceRule);
    registry.add(once);
}

} // namespace rules
