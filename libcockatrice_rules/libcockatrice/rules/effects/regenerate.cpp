// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Regenerate: the support side. The resolve side is game/effects/regenerate_handler.cpp in the network library.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../replacement_spec.h"
#include "../script_support.h"
#include "../target_spec.h"
#include "effect_spec_cache.h"
#include "regenerate_spec.h"

namespace rules
{

RegenerateSpec RegenerateSpec::parse(const ScriptAbility &ability)
{
    RegenerateSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
    }
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    if (spec.hasDefined) {
        spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }
    spec.hasRegenerationAbility = ability.has(QStringLiteral("RegenerationAbility"));
    spec.regenerationAbility = ability.param(QStringLiteral("RegenerationAbility")).trimmed();
    spec.hasRememberObjects = ability.has(QStringLiteral("RememberObjects"));
    return spec;
}

std::shared_ptr<const RegenerateSpec> RegenerateSpec::cached(const ScriptAbility &ability)
{
    return detail::cachedLinkSpec<RegenerateSpec>(ability, RegenerateSpec::parse);
}

namespace
{

/// `Regenerate` on the ability's own permanent (no target), on one targeted permanent, or on the permanents a
/// card-valued `Defined$` names (Self, Enchanted, Equipped, ParentTarget, Remembered, `Valid <selector>`).
/// The resolve side reads Defined$ through the shared resolver (defined_resolver.h), one shield per permanent.
/// `RegenerationAbility$` is a follow-up the shield carries and runs when it is used: it is judged here as
/// its chain will run, with the regenerated card as `ReplacedCard` (read as `Remembered`).
QStringList checkRegenerate(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RegenerationAbility"};
    // Defined$ is judged below (the generic player check doesn't know a permanent's Self), so it is left out here.
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const std::shared_ptr<const RegenerateSpec> spec = RegenerateSpec::cached(ability);
    if (spec->hasValidTgts) {
        if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        } else if (spec->hasDefined) {
            // `Defined$ Targeted` restates the link's own arrow (the handler shields the ValidTgts targets); a
            // filtered or parent form names another set, which the handler does not read beside ValidTgts.
            if (spec->defined.kind != DefinedSpec::Targeted || spec->defined.usesParentTarget() ||
                !spec->defined.selector.source.isEmpty()) {
                reasons.append(QStringLiteral("targets:Regenerate.defined"));
            }
        }
    } else if (spec->hasDefined) {
        reasons.append(spec->defined.reasons(QStringLiteral("Regenerate"), true));
    }
    if (spec->hasRegenerationAbility) {
        const QString &followUp = spec->regenerationAbility;
        if (followUp.isEmpty() || !svars || !svars->contains(followUp)) {
            reasons.append(QStringLiteral("svar-missing:") + followUp);
        } else {
            // The same rewrite the server does when the shield is used (regenerateCard in server_card_effects.cpp):
            // the regenerated card is ReplacedCard, which the chain reads as Remembered.
            QString text = replacementBodyText(svars->value(followUp));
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
    check.check = listCheck(checkRegenerate);
    check.changesBoard = true;
    registry.add(QStringLiteral("Regenerate"), check);
}

} // namespace rules
