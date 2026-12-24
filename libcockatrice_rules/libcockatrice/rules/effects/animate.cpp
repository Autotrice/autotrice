// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Animate: the support side. The resolve side is game/effects/animate_handler.cpp in the network library.

#include "../animate_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// `Animate` on the ability's own permanent or on each targeted permanent, or `AnimateAll` on every matching
/// permanent, until end of turn or permanently, giving a power and toughness, added types and keywords.
/// Colours (set or added) and removed card types or subtypes are read (layers 4 and 5, EndOfTurnBuff).
/// RemoveAllAbilities$ True is read too. Granted abilities and everything else AnimateSpec lists
/// in `unsupported` stay manual.
QStringList checkAnimate(const ScriptAbility &ability, bool, const QMap<QString, QString> *svars)
{
    const QMap<QString, QString> none;
    const AnimateSpec spec = AnimateSpec::parse(ability, svars ? *svars : none);
    QStringList reasons = spec.unsupported;
    // ANIMATE-ALL-PLAYER: an AnimateAll may animate the matching permanents of one targeted player (Mass Diminish,
    // Polymorphist's Jest). AnimateSpec refuses every ValidTgts$ on an AnimateAll, so the player-only form is read
    // here: the handler scopes ValidCards$ to that player's battlefield and the shared target prompt draws its one
    // arrow. A card target, a mixed one, or a target count beyond one stays manual.
    if (spec.all && spec.hasTargets && spec.targets.isSupported() && spec.targets.players != TargetSpec::None &&
        !spec.targets.hasCards) {
        const TargetCountBounds bounds = targetCountBounds(ability);
        if (bounds.amounts.isEmpty() && bounds.min <= 1 && bounds.max == 1) {
            reasons.removeAll(QStringLiteral("target:player"));
            reasons.removeAll(QStringLiteral("target:unexpected"));
        }
    }
    if (spec.targetPtUnavailable()) {
        // The count may read a target an earlier link of the chain chose: name the side so the chain check
        // re-judges it with the chain's target (settleRegisteredReasons).
        if (spec.powerIsExpr && spec.powerExpr.usesTarget() && !spec.defineTargeted) {
            reasons.append(QStringLiteral("expr:Animate.Power"));
        }
        if (spec.toughnessIsExpr && spec.toughnessExpr.usesTarget() && !spec.defineTargeted) {
            reasons.append(QStringLiteral("expr:Animate.Toughness"));
        }
    }
    // One stat alone leaves the other as it is, read per card as the effect resolves: that needs named
    // permanents (not AnimateAll, not remembered cards).
    if (spec.hasPower != spec.hasToughness && (spec.all || spec.defineRemembered)) {
        reasons.append(QStringLiteral("animate:half-pt"));
    }
    reasons.removeDuplicates();
    return reasons;
}

/// `SP$ PermanentCreature` / `SP$ PermanentNoncreature`: a permanent spell written out so it can carry additional
/// costs in `Cost$`. The spell has no effect of its own; resolving it puts it onto the battlefield. The cost is judged
/// where it is paid.
QStringList checkPermanentSpell(const ScriptAbility &ability, bool)
{
    static const QStringList known = {QStringLiteral("Cost"), QStringLiteral("AILogic"),
                                      QStringLiteral("AdditionalDesc"), QStringLiteral("PrecostDesc"),
                                      QStringLiteral("SpellDescription")};
    QStringList reasons;
    for (const auto &pair : ability.params) {
        if (!known.contains(pair.first)) {
            reasons.append(QStringLiteral("param:%1.").arg(ability.api) + pair.first);
        }
    }
    return reasons;
}

} // namespace

void registerAnimateChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAnimate(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAnimate;
    check.changesBoard = true;
    registry.add(QStringLiteral("Animate"), check);
    registry.add(QStringLiteral("AnimateAll"), check);

    EffectCheck permanent;
    permanent.check = checkPermanentSpell;
    permanent.changesBoard = true;
    registry.add(QStringLiteral("PermanentCreature"), permanent);
    registry.add(QStringLiteral("PermanentNoncreature"), permanent);
}

} // namespace rules
