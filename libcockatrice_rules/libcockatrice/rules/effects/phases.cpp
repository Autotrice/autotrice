// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Phases: the support side (PHASING), and EndTurn (exile the stack, end the turn). The resolve side is
// game/effects/phases_handler.cpp in the network library.
//
// Supported: phasing out the targets (ValidTgts$, one or several), a Defined$ subject (Self, Targeted, Enchanted,
// Equipped, Valid <selector>...), the creatures of the target player (`ValidTgts$ Player` with `AllValid$
// Creature.TargetedPlayerCtrl`), any number of a Defined$ subject's cards (`AnyNumber$ True`: the caster picks), and
// the swap "phased-out creatures phase in, creatures with phasing phase out"
// (AllValid$ + PhaseInOrOut$), and the permanents it affects are remembered for the later links of the resolve
// (`RememberAffected$`, `RememberValids$`); "phases out until ..." (`WontPhaseInNormal$ True`: the untap step leaves
// it phased out) and the link that ends it (`Defined$ Remembered | PhaseInOrOut$ True`, optionally `Tapped$ True` on
// what phases in). Everything else on the link is refused with its own reason: other AllValid$, PhaseInOrOut$,
// WontPhaseInNormal$, AnyNumber$ and Tapped$ forms (Tapped$ only on the remembered toggle), UnlessCost$, Condition*.
// The refusals are pinned in t8_691d_phases_refusal_tests_test.cpp.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../target_spec.h"
#include "../token_effect.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// A selector the mass phase-out can judge from the card, the resolving source permanent (`Other`) and the cards the
/// resolve remembered (`IsRemembered`, "all but the ones chosen"). The server's planMass supplies no keyword facts and
/// no other source data, so a selector reading any of them (`Self`, `hasKeyword...`, an X or a share-with test...)
/// stays manual rather than being judged wrongly.
bool isCardOnlySelector(const ValidSelector &selector)
{
    if (!selector.isSupported() || selector.usesX() || selector.usesDefender() || selector.readsDamagedBy() ||
        !selector.keywordsRead().isEmpty() || !selector.shareValidRefs().isEmpty()) {
        return false;
    }
    static const QStringList sourceWords = {"Self",     "Remembered", "Imprinted",   "Chosen",     "Triggered",
                                            "Targeted", "AttachedBy", "EnchantedBy", "EquippedBy", "Enchanted",
                                            "Equipped", "hasKeyword", "withKeyword"};
    const QString source = QString(selector.source).remove(QStringLiteral("IsRemembered"));
    for (const QString &word : sourceWords) {
        if (source.contains(word)) {
            return false;
        }
    }
    return true;
}

/// `Defined$ Remembered | PhaseInOrOut$ True`: each remembered permanent that is phased out phases in, and any other
/// phases out.
bool isRememberedToggle(const ScriptAbility &ability)
{
    return ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") &&
           ability.param(QStringLiteral("PhaseInOrOut")).trimmed() == QLatin1String("True") &&
           !ability.has(QStringLiteral("AllValid")) && !ability.has(QStringLiteral("ValidTgts")) &&
           !ability.has(QStringLiteral("AnyNumber"));
}

/// `AllValid$ Creature.hasKeywordPhasing,Card.phasedOutCreature | PhaseInOrOut$ True` (Time and Tide).
bool isPhasingSwap(const ScriptAbility &ability)
{
    QStringList parts;
    for (const QString &part : ability.param(QStringLiteral("AllValid")).split(QLatin1Char(','))) {
        parts.append(part.trimmed());
    }
    parts.sort();
    return parts == QStringList{"Card.phasedOutCreature", "Creature.hasKeywordPhasing"} &&
           ability.param(QStringLiteral("PhaseInOrOut")).trimmed() == QLatin1String("True") &&
           !ability.has(QStringLiteral("ValidTgts")) && !ability.has(QStringLiteral("Defined"));
}

QStringList checkPhases(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",      "TargetMin",         "TargetMax", "Defined",
                                          "AllValid",       "PhaseInOrOut",      "AnyNumber", "RememberAffected",
                                          "RememberValids", "WontPhaseInNormal", "Tapped"};
    // TargetMax$ / TargetMin$ may be an amount the server counts ("any number of target permanents you control" is
    // `TargetMax$ MaxTgts`, `Count$Valid Permanent.nonLand+YouCtrl`); with the face's SVars at hand it is judged as
    // one, and a count the server can't read stays `expr:Phases.TargetMax`.
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    // "Any number of them phase out": a choice among the cards Defined$ names, so one has to name them.
    if (ability.has(QStringLiteral("AnyNumber")) &&
        (ability.param(QStringLiteral("AnyNumber")).trimmed() != QLatin1String("True") ||
         !ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("ValidTgts")) ||
         ability.has(QStringLiteral("AllValid")))) {
        reasons.append(QStringLiteral("param:Phases.AnyNumber"));
    }
    const bool all = ability.has(QStringLiteral("AllValid"));
    const bool inOrOut = ability.has(QStringLiteral("PhaseInOrOut"));
    const bool toggle = isRememberedToggle(ability);
    if (ability.has(QStringLiteral("WontPhaseInNormal")) &&
        (ability.param(QStringLiteral("WontPhaseInNormal")).trimmed() != QLatin1String("True") || inOrOut)) {
        reasons.append(QStringLiteral("param:Phases.WontPhaseInNormal"));
    }
    if (ability.has(QStringLiteral("Tapped")) &&
        (ability.param(QStringLiteral("Tapped")).trimmed() != QLatin1String("True") || !toggle)) {
        reasons.append(QStringLiteral("param:Phases.Tapped"));
    }
    if (toggle) {
        return reasons;
    }
    if (all || inOrOut) {
        const QString valid = ability.param(QStringLiteral("AllValid")).trimmed();
        if (isPhasingSwap(ability)) {
            return reasons;
        }
        if (all && !inOrOut && valid == QLatin1String("Creature.TargetedPlayerCtrl") &&
            !ability.has(QStringLiteral("Defined"))) {
            const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
            if (target.players != TargetSpec::None && !target.hasCards) {
                return reasons;
            }
        }
        // Mass phase-out: every permanent on the battlefield that matches the selector (Teferi's Realm).
        if (all && !inOrOut && !ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("ValidTgts")) &&
            isCardOnlySelector(ValidSelector::parse(valid))) {
            return reasons;
        }
        if (all) {
            reasons.append(QStringLiteral("param:Phases.AllValid"));
        }
        if (inOrOut) {
            reasons.append(QStringLiteral("param:Phases.PhaseInOrOut"));
        }
    }
    if (ability.has(QStringLiteral("ValidTgts")) &&
        TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
        reasons.append(QStringLiteral("valid:Player"));
    }
    return reasons;
}

/// `DB$ EndTurn` (Day's Undoing, Discontinuity): exile the stack and end the turn. `Defined$ ActivePlayer` is the
/// player whose turn it ends (the only turn there is to end); any other parameter (a different player, Time Stop's
/// combat handling...) is refused with its own reason.
QStringList checkEndTurn(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("Defined"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        reasons.removeAll(QStringLiteral("defined:EndTurn.") + who);
        if (who != QLatin1String("ActivePlayer")) {
            reasons.append(QStringLiteral("param:EndTurn.Defined"));
        }
    }
    return reasons;
}

/// `DB$ EndOfTurn | Defined$ Self | AtEOT$ Sacrifice`: a delayed trigger at the beginning of the next end step. The
/// end-step duty runner does the `AtEOT$` action (EndStepDuty), so the action must be one it knows.
/// `ConditionActivationLimit$ GE4` (Dragon Whelp's fourth activation) compares this turn's activation count of the
/// ability that reached the link; the server counts activations of an ability whose chain carries the key, and
/// refuses the link by hand when the link is not reached from an activated ability.
QStringList checkEndOfTurn(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Defined", "AtEOT", "ValidTgts", "ConditionActivationLimit"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ConditionActivationLimit"))) {
        ConditionCompare compare;
        if (!ConditionCompare::parse(ability.param(QStringLiteral("ConditionActivationLimit")).trimmed(), compare) ||
            !compare.operandSVar.isEmpty() || compare.op == ConditionCompare::Mod) {
            reasons.append(QStringLiteral("param:EndOfTurn.ConditionActivationLimit"));
        }
    }
    if (!ability.has(QStringLiteral("AtEOT"))) {
        reasons.append(QStringLiteral("param:EndOfTurn.AtEOT"));
    }
    if (ability.has(QStringLiteral("Defined"))) {
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        reasons.removeAll(QStringLiteral("defined:EndOfTurn.") + defined);
        if (!DefinedSpec::parse(defined).isSupported()) {
            reasons.append(QStringLiteral("defined:EndOfTurn.") + defined);
        }
    }
    return reasons;
}

/// `DB$ EndCombatPhase` (Mandate of Peace, Merciful Mandate): end the combat phase at once. The resolver exiles the
/// stack and leaves combat for the postcombat main. `ConditionPhases$` (a comma list or an `A->B` range) gates it.
QStringList checkEndCombatPhase(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ConditionPhases"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ConditionPhases")) &&
        !LinkGate::parsePhases(ability.param(QStringLiteral("ConditionPhases")), nullptr)) {
        reasons.append(QStringLiteral("param:EndCombatPhase.ConditionPhases"));
    }
    return reasons;
}

/// `AB$ ReverseTurnOrder` (Aeon Engine): the turn order is a game-wide toggle the server already keeps for the
/// manual "reverse turn order" command.
QStringList checkReverseTurnOrder(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    return checkLinkParams(ability, {}, playerChosen, svars);
}

} // namespace

void registerPhasesChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkPhases(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkPhases;
    registry.add(QStringLiteral("Phases"), check);

    EffectCheck endTurn;
    endTurn.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEndTurn(ability, playerChosen, nullptr);
    };
    endTurn.checkWithSvars = checkEndTurn;
    registry.add(QStringLiteral("EndTurn"), endTurn);

    EffectCheck endOfTurn;
    endOfTurn.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEndOfTurn(ability, playerChosen, nullptr);
    };
    endOfTurn.checkWithSvars = checkEndOfTurn;
    registry.add(QStringLiteral("EndOfTurn"), endOfTurn);

    EffectCheck endCombatPhase;
    endCombatPhase.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEndCombatPhase(ability, playerChosen, nullptr);
    };
    endCombatPhase.checkWithSvars = checkEndCombatPhase;
    registry.add(QStringLiteral("EndCombatPhase"), endCombatPhase);

    EffectCheck reverseTurnOrder;
    reverseTurnOrder.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkReverseTurnOrder(ability, playerChosen, nullptr);
    };
    reverseTurnOrder.checkWithSvars = checkReverseTurnOrder;
    registry.add(QStringLiteral("ReverseTurnOrder"), reverseTurnOrder);
}

} // namespace rules
