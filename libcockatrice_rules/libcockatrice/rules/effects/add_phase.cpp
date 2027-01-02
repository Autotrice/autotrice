// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AddPhase: the support side. The resolve side is game/effects/add_phase_handler.cpp in the
// network library.
//
// Supported: `ExtraPhase$` (Upkeep, Draw, Main1/Main, Combat, BeginCombat, EndCombat, Main2, End/Cleanup — the extra
// phase to insert; `Combat` inserts a whole extra combat, not just its first step), `AfterPhase$` (one of the same
// names; the phase the server is about to leave when the insertion happens, default the phase the effect resolves
// in), `NumPhases$` (an integer, or an SVar the server can count, default 1) and `FollowedBy$` (one of the same
// names; where to resume once every inserted phase is done, default wherever the game would otherwise have gone)
// and `ConditionPlayerTurn$` (`True`/`False`; gates the insertion on whether it is the resolving player's own turn
// when the insertion point is reached) and `ConditionPhases$` (a comma list of phase names, `Main` standing for both
// main phases). `ExtraPhaseDelayedTrigger$` + `ExtraPhaseDelayedTriggerExecute$` are supported for a
// `Mode$ Phase | Phase$ BeginCombat` line on an extra combat, with `Static$ True` or `ValidPlayer$ You` (the extra
// combat's beginning, without the stack, for its controller): the Execute chain runs as each inserted combat begins.
// The chain may only hold untargeted, unconditional `Effect`, `TapAll` and `UntapAll` links that are supported
// themselves. Anything else is refused with its own reason.

#include "add_phase.h"

#include "../check_context.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../script_support.h"
#include "add_phase_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

AddPhaseSpec AddPhaseSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    AddPhaseSpec spec;
    spec.hasConditionPlayerTurn = ability.has(QStringLiteral("ConditionPlayerTurn"));
    spec.conditionPlayerTurn = ability.param(QStringLiteral("ConditionPlayerTurn")).trimmed();
    spec.validConditionPlayerTurn = !spec.hasConditionPlayerTurn || spec.conditionPlayerTurn == QLatin1String("True") ||
                                    spec.conditionPlayerTurn == QLatin1String("False");

    spec.hasConditionPhases = ability.has(QStringLiteral("ConditionPhases"));
    spec.conditionPhasesRaw = ability.param(QStringLiteral("ConditionPhases"));
    if (spec.hasConditionPhases) {
        spec.conditionPhasesValid = addphase::parseConditionPhases(spec.conditionPhasesRaw, &spec.conditionPhases);
    }

    spec.hasBeforeFirstPostCombatMainEnd = ability.has(QStringLiteral("BeforeFirstPostCombatMainEnd"));
    spec.beforeFirstPostCombatMainEnd = ability.param(QStringLiteral("BeforeFirstPostCombatMainEnd")).trimmed();

    spec.hasExtraPhase = ability.has(QStringLiteral("ExtraPhase"));
    spec.extraPhaseRaw = ability.param(QStringLiteral("ExtraPhase"));
    if (addphase::phaseNumber(spec.extraPhaseRaw, &spec.extraPhase)) {
        spec.extraPhaseExit = addphase::extraPhaseExit(spec.extraPhaseRaw, spec.extraPhase);
    }

    spec.hasAfterPhase = ability.has(QStringLiteral("AfterPhase"));
    spec.afterPhaseRaw = ability.param(QStringLiteral("AfterPhase"));
    if (spec.hasAfterPhase) {
        addphase::phaseNumber(spec.afterPhaseRaw, &spec.afterPhase);
    }

    spec.hasFollowedBy = ability.has(QStringLiteral("FollowedBy"));
    spec.followedByRaw = ability.param(QStringLiteral("FollowedBy"));
    if (spec.hasFollowedBy) {
        addphase::phaseNumber(spec.followedByRaw, &spec.followedBy);
    }

    spec.hasNumPhases = ability.has(QStringLiteral("NumPhases"));
    spec.numPhasesRaw = ability.param(QStringLiteral("NumPhases")).trimmed();
    if (spec.hasNumPhases) {
        bool integer = false;
        spec.numPhasesRaw.toInt(&integer);
        if (!integer) {
            const CountExpr expr = svars ? CountExpr::parseAmount(spec.numPhasesRaw, *svars) : CountExpr();
            spec.numPhasesValid = svars && expr.isSupported() && !expr.usesTarget();
        }
    }

    spec.hasExtraPhaseDelayedTrigger = ability.has(QStringLiteral("ExtraPhaseDelayedTrigger"));
    spec.extraPhaseDelayedTrigger = ability.param(QStringLiteral("ExtraPhaseDelayedTrigger")).trimmed();
    spec.hasExtraPhaseDelayedTriggerExecute = ability.has(QStringLiteral("ExtraPhaseDelayedTriggerExecute"));
    spec.extraPhaseDelayedTriggerExecute = ability.param(QStringLiteral("ExtraPhaseDelayedTriggerExecute")).trimmed();

    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
    spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
    return spec;
}

std::shared_ptr<const AddPhaseSpec> AddPhaseSpec::cached(const ScriptAbility &ability,
                                                         const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<AddPhaseSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return AddPhaseSpec::parse(item, map);
        });
}

namespace
{

QStringList checkDelayedTrigger(const AddPhaseSpec &spec, const QMap<QString, QString> *svars)
{
    if (!spec.hasExtraPhaseDelayedTrigger && !spec.hasExtraPhaseDelayedTriggerExecute) {
        return {};
    }
    const QString &triggerName = spec.extraPhaseDelayedTrigger;
    QString next = spec.extraPhaseDelayedTriggerExecute;
    if (!svars || !svars->contains(triggerName) || !svars->contains(next)) {
        return {QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTrigger.svar")};
    }
    QStringList reasons;
    const ScriptAbility trigger = ScriptAbility::parse(svars->value(triggerName));
    const std::shared_ptr<const AddPhaseSpec> triggerSpec = AddPhaseSpec::cached(trigger);
    static const QSet<QString> triggerKeys = {"Static", "Phase", "ValidPlayer", "TriggerDescription"};
    const QString &validPlayer = triggerSpec->validPlayer;
    bool shape = trigger.kind == QLatin1String("Mode") && trigger.api == QLatin1String("Phase") &&
                 trigger.param(QStringLiteral("Phase")).trimmed() == QLatin1String("BeginCombat") &&
                 spec.extraPhase == 4 && (validPlayer.isEmpty() || validPlayer == QLatin1String("You"));
    for (const auto &pair : trigger.params) {
        shape = shape && triggerKeys.contains(pair.first);
    }
    if (!shape) {
        reasons.append(QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTrigger.shape"));
    }
    // A delayed trigger that would use the stack can't be run this way; one that names its player (Moraug's
    // `ValidPlayer$ You`) is run for them as the combat begins, like the Static$ True form.
    if (trigger.param(QStringLiteral("Static")).trimmed() != QLatin1String("True") &&
        validPlayer != QLatin1String("You")) {
        reasons.append(QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTrigger.stack"));
    }
    static const QSet<QString> immediateApis = {"Effect", "TapAll", "UntapAll"};
    for (int depth = 0; !next.isEmpty(); ++depth) {
        const ScriptAbility step = ScriptAbility::parse(svars->value(next));
        const std::shared_ptr<const AddPhaseSpec> stepSpec = AddPhaseSpec::cached(step);
        bool immediate = depth < 8 && immediateApis.contains(step.api) && !stepSpec->hasValidTgts;
        for (const auto &pair : step.params) {
            immediate = immediate && !pair.first.startsWith(QLatin1String("Condition")) &&
                        (pair.first != QLatin1String("Defined") || pair.second.trimmed() == QLatin1String("You"));
        }
        if (!immediate) {
            reasons.append(QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTriggerExecute.%1").arg(step.api));
            break;
        }
        ScriptAbility body = step;
        for (int i = body.params.size() - 1; i >= 0; --i) {
            if (body.params[i].first == QLatin1String("SubAbility")) {
                body.params.removeAt(i);
            }
        }
        reasons.append(checkAbilityLink(body, false, svars));
        next = stepSpec->subAbility;
    }
    return reasons;
}

QStringList checkAddPhase(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ExtraPhase",
                                          "AfterPhase",
                                          "FollowedBy",
                                          "NumPhases",
                                          "ConditionPlayerTurn",
                                          "ConditionPhases",
                                          "BeforeFirstPostCombatMainEnd",
                                          "ExtraPhaseDelayedTrigger",
                                          "ExtraPhaseDelayedTriggerExecute"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const AddPhaseSpec> spec = AddPhaseSpec::cached(ability, svars);
    if (!spec->hasExtraPhase || spec->extraPhase < 0) {
        reasons.append(QStringLiteral("phase:AddPhase.ExtraPhase"));
    }
    if (spec->hasAfterPhase && spec->afterPhase < 0) {
        reasons.append(QStringLiteral("phase:AddPhase.AfterPhase"));
    }
    if (spec->hasFollowedBy && spec->followedBy < 0) {
        reasons.append(QStringLiteral("phase:AddPhase.FollowedBy"));
    }
    if (spec->hasNumPhases && !spec->numPhasesValid) {
        reasons.append(QStringLiteral("expr:AddPhase.NumPhases"));
    }
    if (!spec->validConditionPlayerTurn) {
        reasons.append(QStringLiteral("value:AddPhase.ConditionPlayerTurn"));
    }
    if (spec->hasConditionPhases && !spec->conditionPhasesValid) {
        reasons.append(QStringLiteral("param:AddPhase.ConditionPhases"));
    }
    // BeforeFirstPostCombatMainEnd$ True (World at War): the insertion only happens while no postcombat main phase has
    // ended this turn, and only makes sense after the second main phase (`AfterPhase$ Main2`).
    if (spec->hasBeforeFirstPostCombatMainEnd &&
        (spec->beforeFirstPostCombatMainEnd != QLatin1String("True") || spec->afterPhase != 9)) {
        reasons.append(QStringLiteral("param:AddPhase.BeforeFirstPostCombatMainEnd"));
    }
    reasons.append(checkDelayedTrigger(*spec, svars));
    return reasons;
}

} // namespace

namespace addphase
{

bool parseConditionPhases(const QString &list, QList<int> *out)
{
    QList<int> phases;
    for (const QString &raw : list.split(QLatin1Char(','))) {
        const QString name = raw.trimmed();
        if (name == QLatin1String("Main")) {
            phases << 3 << 9;
            continue;
        }
        int number = -1;
        if (!phaseNumber(name, &number)) {
            return false;
        }
        phases.append(number);
    }
    if (out) {
        *out = phases;
    }
    return true;
}

bool phaseNumber(const QString &name, int *out)
{
    static const QHash<QString, int> names = {
        // `Beginning` is the whole beginning phase (untap, upkeep, draw): Sphinx of the Second Sun and the like
        // insert it after a main phase, so it starts at the untap step and runs through the draw step.
        {QStringLiteral("Beginning"), 0},
        {QStringLiteral("Untap"), 0},
        {QStringLiteral("Upkeep"), 1},
        {QStringLiteral("Draw"), 2},
        {QStringLiteral("Main1"), 3},
        {QStringLiteral("Main"), 3},
        {QStringLiteral("BeginCombat"), 4},
        {QStringLiteral("Combat"), 4},
        {QStringLiteral("DeclareAttackers"), 5},
        {QStringLiteral("DeclareBlockers"), 6},
        {QStringLiteral("CombatDamage"), 7},
        {QStringLiteral("EndCombat"), 8},
        {QStringLiteral("Main2"), 9},
        {QStringLiteral("End"), 10},
        // Forge spells the end step `End of Turn` (Y'shtola Rhul's extra end step).
        {QStringLiteral("End of Turn"), 10},
        {QStringLiteral("EndOfTurn"), 10},
        {QStringLiteral("Cleanup"), 10},
    };
    const auto it = names.constFind(name.trimmed());
    if (it == names.constEnd()) {
        return false;
    }
    if (out) {
        *out = it.value();
    }
    return true;
}

bool phaseNumber(const QString &name)
{
    return phaseNumber(name, nullptr);
}

/// `ExtraPhase$ Combat` inserts a whole extra combat (begin combat through end of combat), not only its first step;
/// every other name is a single phase, so its own exit is the insertion itself.
int extraPhaseExit(const QString &name, int startPhase)
{
    const QString trimmed = name.trimmed();
    if (trimmed == QLatin1String("Combat")) {
        return 8;
    }
    // The beginning phase is three steps: it ends with the draw step, so the insertion resumes after it.
    if (trimmed == QLatin1String("Beginning")) {
        return 2;
    }
    return startPhase;
}

} // namespace addphase

void registerAddPhaseChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkAddPhase);
    check.changesBoard = false;
    registry.add(QStringLiteral("AddPhase"), check);
}

} // namespace rules
