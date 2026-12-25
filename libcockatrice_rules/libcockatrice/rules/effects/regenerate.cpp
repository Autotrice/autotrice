// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Regenerate: the support side. The resolve side is game/effects/regenerate_handler.cpp in the network library.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../script_support.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// `Regenerate` on the ability's own permanent (no target), on one targeted permanent, or on the permanents a
/// card-valued `Defined$` names (Self, Enchanted, Equipped, ParentTarget, Remembered, `Valid <selector>`: COMBAT-REQS).
/// The resolve side reads Defined$ through the shared resolver (defined_resolver.h), one shield per permanent.
/// `RegenerationAbility$` is a follow-up the shield carries and runs when it is used (t8-488): it is judged here as
/// its chain will run, with the regenerated card as `ReplacedCard` (read as `Remembered`).
QStringList checkRegenerate(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RegenerationAbility"};
    // Defined$ is judged below (the generic player check doesn't know a permanent's Self), so it is left out here.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (target.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        } else if (ability.has(QStringLiteral("Defined"))) {
            // `Defined$ Targeted` restates the link's own arrow (the handler shields the ValidTgts targets); a
            // filtered or parent form names another set, which the handler does not read beside ValidTgts.
            const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
            if (defined.kind != DefinedSpec::Targeted || defined.usesParentTarget() ||
                !defined.selector.source.isEmpty()) {
                reasons.append(QStringLiteral("targets:Regenerate.defined"));
            }
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        reasons.append(DefinedSpec::parse(ability.param(QStringLiteral("Defined")).trimmed())
                           .reasons(QStringLiteral("Regenerate"), true));
    }
    if (ability.has(QStringLiteral("RegenerationAbility"))) {
        const QString followUp = ability.param(QStringLiteral("RegenerationAbility")).trimmed();
        if (followUp.isEmpty() || !svars || !svars->contains(followUp)) {
            reasons.append(QStringLiteral("svar-missing:") + followUp);
        } else {
            // The same rewrite the server does when the shield is used (regenerateCard in server_card_effects.cpp):
            // the regenerated card is ReplacedCard, which the chain reads as Remembered.
            QString text = svars->value(followUp);
            text.replace(QLatin1String("ReplacedCardController"), QLatin1String("ReplacedPlayer"));
            text.replace(QLatin1String("ReplacedCard"), QLatin1String("Remembered"));
            ScriptAbility sub = ScriptAbility::parse(text);
            // A nested RegenerationAbility of the follow-up is not judged again (no cycle).
            sub.params.removeIf(
                [](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("RegenerationAbility"); });
            reasons.append(checkAbilityLink(sub, playerChosen, svars));
        }
    }
    return reasons;
}

} // namespace

void registerRegenerateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkRegenerate(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkRegenerate;
    check.changesBoard = true;
    registry.add(QStringLiteral("Regenerate"), check);
}

} // namespace rules
