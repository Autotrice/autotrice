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

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "effect_static.h"

namespace rules
{

namespace
{

void checkPlayerTargets(const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty()) {
            reasons.append(QStringLiteral("valid:%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
    }
}

QStringList checkSkipPhase(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined", "ValidTgts", "TargetMin", "TargetMax",
                                          "Step",    "Phase",     "Start",     "Duration"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    checkPlayerTargets(ability, reasons);
    const QString step = ability.param(QStringLiteral("Step")).trimmed();
    const QString phase = ability.param(QStringLiteral("Phase")).trimmed();
    if (!(step == QLatin1String("Draw") && phase.isEmpty()) && !(step == QLatin1String("Untap") && phase.isEmpty()) &&
        !(step.isEmpty() && (phase == QLatin1String("BeginCombat") || phase == QLatin1String("Main")))) {
        reasons.append(QStringLiteral("phase:SkipPhase.%1").arg(step.isEmpty() ? phase : step));
    }
    const QString start = ability.param(QStringLiteral("Start")).trimmed();
    const QString duration = ability.param(QStringLiteral("Duration")).trimmed();
    if (duration == QLatin1String("CurrentStep")) {
        // BEGINPHASE-OPTIONAL: leaves the draw step now under way (the offer card_script.cpp grows from the line).
        if (step != QLatin1String("Draw") || !start.isEmpty() || ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("value:SkipPhase.Duration"));
        }
        return reasons;
    }
    if (duration == QLatin1String("UntilTheEndOfTargetedNextTurn")) {
        if (start != QLatin1String("FromNext") || !ability.has(QStringLiteral("ValidTgts"))) {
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

QStringList checkExtraTurnDelayedTrigger(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    const QString triggerKey = QStringLiteral("ExtraTurnDelayedTrigger");
    const QString executeKey = QStringLiteral("ExtraTurnDelayedTriggerExecute");
    const bool hasTrigger = ability.has(triggerKey);
    const bool hasExecute = ability.has(executeKey);
    if (!hasTrigger && !hasExecute) {
        return {};
    }
    if (!hasTrigger) {
        return {QStringLiteral("param:AddTurn.ExtraTurnDelayedTriggerExecute")};
    }
    const QString triggerName = ability.param(triggerKey).trimmed();
    const QString explicitExec = ability.param(executeKey).trimmed();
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
    checkPlayerTargets(ability, reasons);
    if (ability.has(QStringLiteral("SkipUntap")) &&
        ability.param(QStringLiteral("SkipUntap")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:AddTurn.SkipUntap"));
    }
    if (ability.has(QStringLiteral("NumTurns"))) {
        const QString text = ability.param(QStringLiteral("NumTurns")).trimmed();
        bool integer = false;
        text.toInt(&integer);
        if (!integer && !(svars && CountExpr::parseAmount(text, *svars).isSupported() &&
                          !CountExpr::parseAmount(text, *svars).usesTarget())) {
            reasons.append(QStringLiteral("expr:%1.NumTurns").arg(ability.api));
        }
    }
    if (ability.api == QLatin1String("AddTurn")) {
        reasons.append(checkExtraTurnDelayedTrigger(ability, svars));
    }
    return reasons;
}

} // namespace

void registerExtraTurnChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkExtraTurn(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkExtraTurn;
    check.changesBoard = false;
    check.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("AddTurn"), check);
    registry.add(QStringLiteral("SkipTurn"), check);

    EffectCheck phaseCheck;
    phaseCheck.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkSkipPhase(ability, playerChosen, nullptr);
    };
    phaseCheck.checkWithSvars = checkSkipPhase;
    phaseCheck.changesBoard = false;
    phaseCheck.definedNamesPlayers = true; // #2283: Defined$ names players; a damaged permanent is no player
    registry.add(QStringLiteral("SkipPhase"), phaseCheck);
}

} // namespace rules
