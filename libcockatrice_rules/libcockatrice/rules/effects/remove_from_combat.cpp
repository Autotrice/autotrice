// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// RemoveFromCombat and ChangeCombatants: the support side. The resolve side is
// game/effects/remove_from_combat_handler.cpp in the network library.
//
// The creatures are the ability's own permanent (no Defined$ or `Self`), the link's target (`ValidTgts$`, usually
// `Creature.attacking,Creature.blocking`) or a card-valued `Defined$` (Targeted, Enchanted, TriggeredAttackerLKICopy,
// `Valid ...`). `UnblockCreaturesBlockedOnlyBy$` (attackers that only the removed creature blocked become unblocked)
// reads Self, Targeted or a card-valued form of the same creatures. `RememberRemovedFromCombat$ True` keeps the
// creatures actually removed for the later links (Illusionist's Gambit untaps them and makes a delayed trigger).
//
// ChangeCombatants (rule 508.4-style reselect of what an attacker attacks): the attacker is the ability's own permanent
// (`Defined$ Self`) or the link's target (`ValidTgts$ Creature.attacking`). `Attacking$ True` lets the controller pick
// any other player or planeswalker; `Attacking$ Player.OpponentOf CardController` is the same pick, since every other
// player is an opponent (no teams). Battles are not offered.
// `Defined$ Remembered` is read in one chain only (MADE-CARD-ATTACKING, makeCardEntersAttacking in make_card.cpp): the
// `MakeCard | RememberMade$ True` just before it conjures its card onto the battlefield, which enters combat attacking
// the player the controller picks. Reassigning blockers (`Blockers$`) and every other value stay manual.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "seek_make_card.h"

namespace rules
{

namespace
{

QStringList checkRemoveFromCombat(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "UnblockCreaturesBlockedOnlyBy",
                                          "RememberRemovedFromCombat"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("Defined") || pair.first == QLatin1String("UnblockCreaturesBlockedOnlyBy");
    });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString api = QStringLiteral("RemoveFromCombat");
    if (ability.has(QStringLiteral("RememberRemovedFromCombat")) &&
        ability.param(QStringLiteral("RememberRemovedFromCombat")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:RemoveFromCombat.RememberRemovedFromCombat"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        if (ability.has(QStringLiteral("Defined")) && defined != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:RemoveFromCombat.defined"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        reasons.append(DefinedSpec::parse(ability.param(QStringLiteral("Defined")).trimmed()).reasons(api, true));
    }
    if (ability.has(QStringLiteral("UnblockCreaturesBlockedOnlyBy"))) {
        const QString who = ability.param(QStringLiteral("UnblockCreaturesBlockedOnlyBy")).trimmed();
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        // Only the removed creatures themselves: Self when the ability's own permanent is removed, Targeted for a
        // target.
        const bool own = who == QLatin1String("Self") && (defined.isEmpty() || defined == QLatin1String("Self"));
        const bool targeted = who == QLatin1String("Targeted") && ability.has(QStringLiteral("ValidTgts"));
        // A triggered card's LKI copy is the same creature as the triggered card itself: Forge spells the
        // removed creature one way and the unblock rule the other (TriggeredBlockerLKICopy / TriggeredBlocker).
        const auto withoutLkiCopy = [](QString text) {
            if (text.endsWith(QLatin1String("LKICopy"))) {
                text.chop(7);
            }
            return text;
        };
        const bool sameTriggered = who.contains(QLatin1String("Triggered")) &&
                                   defined.contains(QLatin1String("Triggered")) &&
                                   withoutLkiCopy(who) == withoutLkiCopy(defined);
        if (!own && !targeted && !sameTriggered) {
            reasons.append(QStringLiteral("param:RemoveFromCombat.UnblockCreaturesBlockedOnlyBy"));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkChangeCombatants(const ScriptAbility &ability,
                                  bool playerChosen,
                                  const QMap<QString, QString> *svars = nullptr)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Attacking"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString api = QStringLiteral("ChangeCombatants");
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        if (ability.has(QStringLiteral("Defined")) && defined != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:ChangeCombatants.defined"));
        }
    } else if (defined == QLatin1String("Remembered") && svars && changeCombatantsAfterMadeCard(ability, *svars)) {
        // MADE-CARD-ATTACKING: the card the MakeCard just before conjured enters combat attacking.
    } else if (defined != QLatin1String("Self")) {
        // A `Valid <selector>` subject names every matching creature on the battlefield; the handler reselects each
        // attacking one in turn (the shared Defined$ reader, definedresolver::resolveCards).
        const DefinedSpec named = DefinedSpec::parse(defined);
        if (named.kind == DefinedSpec::ValidCards) {
            for (const QString &reason : named.reasons(api, true)) {
                reasons.append(reason);
            }
        } else {
            reasons.append(
                QStringLiteral("defined:%1.%2").arg(api, defined.isEmpty() ? QStringLiteral("none") : defined));
        }
    }
    const QString attacking = ability.param(QStringLiteral("Attacking")).trimmed();
    if (attacking != QLatin1String("True") && attacking != QLatin1String("Player.OpponentOf CardController")) {
        reasons.append(QStringLiteral("param:%1.Attacking").arg(api));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerRemoveFromCombatChecks(EffectRegistry &registry)
{
    EffectCheck change;
    change.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChangeCombatants(ability, playerChosen);
    };
    change.checkWithSvars = checkChangeCombatants;
    // #2283: the handler reads only the source or the link's target (planChange), never another Defined$ form.
    change.readsDefined = [](const ScriptAbility &, const QString &) { return false; };
    change.changesBoard = true;
    registry.add(QStringLiteral("ChangeCombatants"), change);
    EffectCheck check;
    check.check = checkRemoveFromCombat;
    // #2283: the handler reads card-valued Defined$ forms only (definedresolver::resolveCards); a player keeps its
    // reason.
    check.readsDefined = [](const ScriptAbility &, const QString &form) {
        return DefinedSpec::parse(form).isSupported();
    };
    check.changesBoard = true;
    registry.add(QStringLiteral("RemoveFromCombat"), check);
}

} // namespace rules
