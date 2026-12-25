// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// AddPhase (API-ADD-PHASE): the support side. The resolve side is game/effects/add_phase_handler.cpp in the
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

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../script_support.h"

namespace rules
{

namespace
{

QStringList checkDelayedTrigger(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    const QString triggerKey = QStringLiteral("ExtraPhaseDelayedTrigger");
    const QString executeKey = QStringLiteral("ExtraPhaseDelayedTriggerExecute");
    if (!ability.has(triggerKey) && !ability.has(executeKey)) {
        return {};
    }
    const QString triggerName = ability.param(triggerKey).trimmed();
    QString next = ability.param(executeKey).trimmed();
    if (!svars || !svars->contains(triggerName) || !svars->contains(next)) {
        return {QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTrigger.svar")};
    }
    QStringList reasons;
    int start = -1;
    addphase::phaseNumber(ability.param(QStringLiteral("ExtraPhase")), &start);
    const ScriptAbility trigger = ScriptAbility::parse(svars->value(triggerName));
    static const QSet<QString> triggerKeys = {"Static", "Phase", "ValidPlayer", "TriggerDescription"};
    const QString validPlayer = trigger.param(QStringLiteral("ValidPlayer")).trimmed();
    bool shape = trigger.kind == QLatin1String("Mode") && trigger.api == QLatin1String("Phase") &&
                 trigger.param(QStringLiteral("Phase")).trimmed() == QLatin1String("BeginCombat") && start == 4 &&
                 (validPlayer.isEmpty() || validPlayer == QLatin1String("You"));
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
        const ScriptAbility link = ScriptAbility::parse(svars->value(next));
        bool immediate = depth < 8 && immediateApis.contains(link.api) && !link.has(QStringLiteral("ValidTgts"));
        for (const auto &pair : link.params) {
            immediate = immediate && !pair.first.startsWith(QLatin1String("Condition")) &&
                        (pair.first != QLatin1String("Defined") || pair.second.trimmed() == QLatin1String("You"));
        }
        if (!immediate) {
            reasons.append(QStringLiteral("trigger:AddPhase.ExtraPhaseDelayedTriggerExecute.%1").arg(link.api));
            break;
        }
        ScriptAbility body = link;
        for (int i = body.params.size() - 1; i >= 0; --i) {
            if (body.params[i].first == QLatin1String("SubAbility")) {
                body.params.removeAt(i);
            }
        }
        reasons.append(checkAbilityLink(body, false, svars));
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return reasons;
}

/// `ConditionPhases$` is a comma list of phase names; `Main` stands for both main phases.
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
        if (!addphase::phaseNumber(name, &number)) {
            return false;
        }
        phases.append(number);
    }
    if (out) {
        *out = phases;
    }
    return true;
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
    if (!ability.has(QStringLiteral("ExtraPhase")) ||
        !addphase::phaseNumber(ability.param(QStringLiteral("ExtraPhase")))) {
        reasons.append(QStringLiteral("phase:AddPhase.ExtraPhase"));
    }
    if (ability.has(QStringLiteral("AfterPhase")) &&
        !addphase::phaseNumber(ability.param(QStringLiteral("AfterPhase")))) {
        reasons.append(QStringLiteral("phase:AddPhase.AfterPhase"));
    }
    // An insertion after the end step (Y'shtola Rhul's extra end step) would have to begin at the turn change, which
    // does not consult the extra-phase queue: the entry would never fire, so the link stays manual.
    int afterNumber = -1;
    if (ability.has(QStringLiteral("AfterPhase")) &&
        addphase::phaseNumber(ability.param(QStringLiteral("AfterPhase")), &afterNumber) && afterNumber == 10) {
        reasons.append(QStringLiteral("param:AddPhase.AfterPhase"));
    }
    if (ability.has(QStringLiteral("FollowedBy")) &&
        !addphase::phaseNumber(ability.param(QStringLiteral("FollowedBy")))) {
        reasons.append(QStringLiteral("phase:AddPhase.FollowedBy"));
    }
    if (ability.has(QStringLiteral("NumPhases"))) {
        const QString text = ability.param(QStringLiteral("NumPhases")).trimmed();
        bool integer = false;
        text.toInt(&integer);
        if (!integer && !(svars && CountExpr::parseAmount(text, *svars).isSupported() &&
                          !CountExpr::parseAmount(text, *svars).usesTarget())) {
            reasons.append(QStringLiteral("expr:AddPhase.NumPhases"));
        }
    }
    if (ability.has(QStringLiteral("ConditionPlayerTurn"))) {
        const QString value = ability.param(QStringLiteral("ConditionPlayerTurn")).trimmed();
        if (value != QLatin1String("True") && value != QLatin1String("False")) {
            reasons.append(QStringLiteral("value:AddPhase.ConditionPlayerTurn"));
        }
    }
    if (ability.has(QStringLiteral("ConditionPhases")) &&
        !parseConditionPhases(ability.param(QStringLiteral("ConditionPhases")), nullptr)) {
        reasons.append(QStringLiteral("param:AddPhase.ConditionPhases"));
    }
    // BeforeFirstPostCombatMainEnd$ True (World at War): the insertion only happens while no postcombat main phase has
    // ended this turn, and only makes sense after the second main phase (`AfterPhase$ Main2`).
    if (ability.has(QStringLiteral("BeforeFirstPostCombatMainEnd"))) {
        int after = -1;
        if (ability.param(QStringLiteral("BeforeFirstPostCombatMainEnd")).trimmed() != QLatin1String("True") ||
            !addphase::phaseNumber(ability.param(QStringLiteral("AfterPhase")), &after) || after != 9) {
            reasons.append(QStringLiteral("param:AddPhase.BeforeFirstPostCombatMainEnd"));
        }
    }
    reasons.append(checkDelayedTrigger(ability, svars));
    return reasons;
}

} // namespace

namespace addphase
{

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
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAddPhase(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAddPhase;
    check.changesBoard = false;
    registry.add(QStringLiteral("AddPhase"), check);
}

} // namespace rules
