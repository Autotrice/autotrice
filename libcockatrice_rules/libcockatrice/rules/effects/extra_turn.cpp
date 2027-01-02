// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AddTurn, SkipTurn and SkipPhase: the support side. The resolve side is game/effects/extra_turn_handler.cpp in the
// network library.
//
// Supported: `Defined$` (You when absent) or a player `ValidTgts$`, and `NumTurns$` (an integer, or an SVar the
// server can count). AddTurn also takes `SkipUntap$ True`: the extra turn starts without its untap step, and
// `ExtraTurnDelayedTrigger$` + `ExtraTurnDelayedTriggerExecute$` for a `ThisTurn$ True | Mode$ Phase` delayed trigger
// registered when that extra turn begins (with its own Execute chain checked like an Effect's trigger). Refused with
// their own reason: NoSchemes$, PlayerTurn$ and anything else.
//
// SkipPhase takes the same players, `Step$ Draw`, `Step$ Untap`, `Phase$ BeginCombat` (the whole combat phase) or
// `Phase$ Main` (both main phases), and one of these spans: no Duration$ (the next one, whenever it comes),
// `Duration$ NextThisTurn` (the next one this turn), `Duration$ EndOfTurn` (every one this turn), or
// `Start$ FromNext` with `Duration$ UntilTheEndOfTargetedNextTurn` on a target player (every one of that player's
// next turn). Other steps, phases and spans are refused; extra_turn_handler.cpp reads exactly the same shapes.

#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "effect_static.h"
#include "extra_turn_spec.h"

namespace rules
{

ExtraTurnSpec ExtraTurnSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    ExtraTurnSpec spec;
    spec.defined = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }

    spec.step = ability.param(QStringLiteral("Step")).trimmed();
    spec.phase = ability.param(QStringLiteral("Phase")).trimmed();
    spec.start = ability.param(QStringLiteral("Start")).trimmed();
    spec.duration = ability.param(QStringLiteral("Duration")).trimmed();

    bool phaseOk = true;
    if (spec.step == QLatin1String("Draw") && spec.phase.isEmpty()) {
        spec.phaseSkipMask = 1u << 2;
    } else if (spec.step == QLatin1String("Untap") && spec.phase.isEmpty()) {
        spec.phaseSkipMask = 1u << 0;
    } else if (spec.step.isEmpty() && spec.phase == QLatin1String("BeginCombat")) {
        spec.phaseSkipMask = 0; // beginning of combat through end of combat
        for (int p = 4; p <= 8; ++p) {
            spec.phaseSkipMask |= 1u << p;
        }
    } else if (spec.step.isEmpty() && spec.phase == QLatin1String("Main")) {
        spec.phaseSkipMask = (1u << 3) | (1u << 9); // both main phases
    } else {
        phaseOk = false;
    }
    if (phaseOk) {
        if (spec.duration == QLatin1String("UntilTheEndOfTargetedNextTurn")) {
            spec.phaseSkipSpan = SkipSpan::WholeNextTurn;
            spec.phaseSkipValid = spec.start == QLatin1String("FromNext") && spec.hasValidTgts;
        } else if (spec.duration.isEmpty()) {
            spec.phaseSkipSpan = SkipSpan::NextOne;
            spec.phaseSkipValid = spec.start.isEmpty();
        } else if (spec.duration == QLatin1String("NextThisTurn")) {
            spec.phaseSkipSpan = SkipSpan::NextOneThisTurn;
            spec.phaseSkipValid = spec.start.isEmpty();
        } else if (spec.duration == QLatin1String("EndOfTurn")) {
            spec.phaseSkipSpan = SkipSpan::WholeTurn;
            spec.phaseSkipValid = spec.start.isEmpty();
        }
    }

    spec.hasSkipUntap = ability.has(QStringLiteral("SkipUntap"));
    spec.skipUntap = ability.param(QStringLiteral("SkipUntap")).trimmed();

    spec.hasNumTurns = ability.has(QStringLiteral("NumTurns"));
    spec.numTurnsRaw = ability.param(QStringLiteral("NumTurns")).trimmed();
    if (spec.hasNumTurns) {
        bool integer = false;
        spec.numTurnsRaw.toInt(&integer);
        if (!integer) {
            const CountExpr expr = svars ? CountExpr::parseAmount(spec.numTurnsRaw, *svars) : CountExpr();
            spec.numTurnsValid = svars && expr.isSupported() && !expr.usesTarget();
        }
    }

    spec.hasExtraTurnDelayedTrigger = ability.has(QStringLiteral("ExtraTurnDelayedTrigger"));
    spec.extraTurnDelayedTrigger = ability.param(QStringLiteral("ExtraTurnDelayedTrigger")).trimmed();
    spec.hasExtraTurnDelayedTriggerExecute = ability.has(QStringLiteral("ExtraTurnDelayedTriggerExecute"));
    spec.extraTurnDelayedTriggerExecute = ability.param(QStringLiteral("ExtraTurnDelayedTriggerExecute")).trimmed();
    spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
    return spec;
}

std::shared_ptr<const ExtraTurnSpec> ExtraTurnSpec::cached(const ScriptAbility &ability,
                                                           const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<ExtraTurnSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return ExtraTurnSpec::parse(item, map);
        });
}

namespace
{

void checkPlayerTargets(const ScriptAbility &ability, const ExtraTurnSpec &spec, QStringList &reasons)
{
    if (spec.hasValidTgts && (spec.validTgts.players == TargetSpec::None || !spec.validTgts.cardTerms.isEmpty())) {
        reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
    }
}

QStringList checkSkipPhase(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined", "ValidTgts", "TargetMin", "TargetMax",
                                          "Step",    "Phase",     "Start",     "Duration"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const ExtraTurnSpec> spec = ExtraTurnSpec::cached(ability, svars);
    checkPlayerTargets(ability, *spec, reasons);
    const QString &step = spec->step;
    const QString &phase = spec->phase;
    if (!(step == QLatin1String("Draw") && phase.isEmpty()) && !(step == QLatin1String("Untap") && phase.isEmpty()) &&
        !(step.isEmpty() && (phase == QLatin1String("BeginCombat") || phase == QLatin1String("Main")))) {
        reasons.append(QStringLiteral("phase:SkipPhase.%1").arg(step.isEmpty() ? phase : step));
    }
    const QString &start = spec->start;
    const QString &duration = spec->duration;
    if (duration == QLatin1String("CurrentStep")) {
        // Leaves the draw step now under way (the offer card_script.cpp grows from the line).
        if (step != QLatin1String("Draw") || !start.isEmpty() || spec->hasValidTgts) {
            reasons.append(QStringLiteral("value:SkipPhase.Duration"));
        }
        return reasons;
    }
    if (duration == QLatin1String("UntilTheEndOfTargetedNextTurn")) {
        if (start != QLatin1String("FromNext") || !spec->hasValidTgts) {
            reasons.append(QStringLiteral("value:SkipPhase.Duration"));
        }
        return reasons;
    }
    if (!start.isEmpty()) {
        reasons.append(QStringLiteral("value:SkipPhase.Start"));
    }
    if (!duration.isEmpty() && duration != QLatin1String("NextThisTurn") && duration != QLatin1String("EndOfTurn")) {
        reasons.append(QStringLiteral("value:SkipPhase.Duration"));
    }
    return reasons;
}

QStringList checkExtraTurnDelayedTrigger(const ExtraTurnSpec &spec, const QMap<QString, QString> *svars)
{
    if (!spec.hasExtraTurnDelayedTrigger && !spec.hasExtraTurnDelayedTriggerExecute) {
        return {};
    }
    if (!spec.hasExtraTurnDelayedTrigger) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTriggerExecute")};
    }
    const QString &triggerName = spec.extraTurnDelayedTrigger;
    const QString &explicitExec = spec.extraTurnDelayedTriggerExecute;
    if (!svars || triggerName.isEmpty() || !svars->contains(triggerName)) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTrigger")};
    }
    const QString rawText = svars->value(triggerName).trimmed();
    const ScriptAbility raw = ScriptAbility::parse(QStringLiteral("DB$ DelayedTrigger | ") + rawText);
    if (!raw.isValid() || raw.param(QStringLiteral("ThisTurn")).trimmed() != QLatin1String("True") ||
        raw.param(QStringLiteral("Mode")).trimmed() != QLatin1String("Phase")) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTrigger")};
    }
    static const QSet<QString> allowedRaw = {"ThisTurn",          "Static", "Mode", "Phase", "ValidPlayer", "Execute",
                                             "TriggerDescription"};
    for (const auto &pair : raw.params) {
        if (!allowedRaw.contains(pair.first)) {
            return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTrigger")};
        }
    }
    const QString rawExec = raw.param(QStringLiteral("Execute")).trimmed();
    if (!rawExec.isEmpty() && !explicitExec.isEmpty() && rawExec != explicitExec) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTriggerExecute")};
    }
    const QString execName = explicitExec.isEmpty() ? rawExec : explicitExec;
    if (execName.isEmpty() || !svars->contains(execName)) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTriggerExecute")};
    }
    const ScriptAbility trigger = extraTurnDelayedTriggerLine(rawText, execName);
    if (!trigger.isValid() || trigger.kind != QLatin1String("Mode") || trigger.api != QLatin1String("Phase")) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTrigger")};
    }
    CardFace scratch;
    scratch.svars = *svars;
    return checkEffectTriggerLine(scratch, trigger, /*remembers=*/false, /*delayed=*/true);
}

QStringList checkExtraTurn(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowedAdd = {"Defined",
                                             "ValidTgts",
                                             "TargetMin",
                                             "TargetMax",
                                             "NumTurns",
                                             "SkipUntap",
                                             "ExtraTurnDelayedTrigger",
                                             "ExtraTurnDelayedTriggerExecute"};
    static const QSet<QString> allowedSkip = {"Defined",   "ValidTgts", "TargetMin",
                                              "TargetMax", "NumTurns",  "SkipUntap"};
    const QSet<QString> &allowed = ability.api == QLatin1String("AddTurn") ? allowedAdd : allowedSkip;
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const ExtraTurnSpec> spec = ExtraTurnSpec::cached(ability, svars);
    checkPlayerTargets(ability, *spec, reasons);
    if (spec->hasSkipUntap && spec->skipUntap != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:AddTurn.SkipUntap"));
    }
    if (spec->hasNumTurns && !spec->numTurnsValid) {
        reasons.append(QStringLiteral("expr:%1.NumTurns").arg(ability.api));
    }
    if (ability.api == QLatin1String("AddTurn")) {
        reasons.append(checkExtraTurnDelayedTrigger(*spec, svars));
    }
    return reasons;
}

} // namespace

void registerExtraTurnChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkExtraTurn);
    check.changesBoard = false;
    check.definedNamesPlayers = true; // Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("AddTurn"), check);
    registry.add(QStringLiteral("SkipTurn"), check);

    EffectCheck phaseCheck;
    phaseCheck.check = listCheck(checkSkipPhase);
    phaseCheck.changesBoard = false;
    phaseCheck.definedNamesPlayers = true; // Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("SkipPhase"), phaseCheck);
}

} // namespace rules
