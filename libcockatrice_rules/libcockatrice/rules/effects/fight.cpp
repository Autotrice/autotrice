// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Fight: the support side. The resolve side is game/effects/fight_handler.cpp in the network library.

#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// `Fight`: two creatures each deal damage equal to their power to the other. The fighters are two targets
/// (`TargetMin$ 2 | TargetMax$ 2`), or `Defined$` cards (Self, Targeted, Enchanted, Equipped, Remembered) with or
/// without one more target (`Defined$ Self | ValidTgts$ ...`). The server refuses a resolve that does not end up
/// with exactly two creatures (a Defined$-less, target-less fight is Defined$ Self). Extra target restrictions and
/// other Defined$ forms stay manual.
QStringList checkFight(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts",  "TargetMin",           "TargetMax",          "Defined",
                                          "ExcessSVar", "ExcessSVarCondition", "ReplaceDyingDefined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // EXCESS-DAMAGE: the excess damage dealt to a fighter is stored in an SVar later links read; the condition
    // (a Valid$ selector on the damaged fighter) gates the store.
    if (ability.has(QStringLiteral("ExcessSVar")) && ability.param(QStringLiteral("ExcessSVar")).trimmed().isEmpty()) {
        reasons.append(QStringLiteral("param:Fight.ExcessSVar"));
    }
    if (ability.has(QStringLiteral("ExcessSVarCondition")) &&
        !ValidSelector::parse(ability.param(QStringLiteral("ExcessSVarCondition"))).isSupported()) {
        reasons.append(QStringLiteral("param:Fight.ExcessSVarCondition"));
    }
    const bool hasTgts = ability.has(QStringLiteral("ValidTgts"));
    const bool hasDefined = ability.has(QStringLiteral("Defined"));
    // A1: with neither, Forge's Defined$ defaults to Self, like every other no-subject effect; the server reads the
    // same default and refuses the resolve when that leaves fewer than two creatures.
    if (hasDefined) {
        const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        reasons.append(defined.reasons(QStringLiteral("Fight"), false));
        // FIGHT-DIVIDED: `Defined$ ParentTarget` with a target of its own is the earlier link's card fighting this
        // link's ("... fights up to one target creature"). `Defined$ Targeted` has no second creature to name.
        const bool parent = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("ParentTarget");
        if (hasTgts && defined.needsTarget() && !parent) {
            reasons.append(QStringLiteral("targets:Fight.count"));
        }
    }
    if (hasTgts) {
        if (TargetSpec::parse(ability.param(QStringLiteral("ValidTgts"))).players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
        const QString min = ability.param(QStringLiteral("TargetMin")).trimmed();
        const QString max = ability.param(QStringLiteral("TargetMax")).trimmed();
        const bool countOk = hasDefined ? ((min.isEmpty() || min == QLatin1String("0") || min == QLatin1String("1")) &&
                                           (max.isEmpty() || max == QLatin1String("1")))
                                        : (min == QLatin1String("2") && max == QLatin1String("2"));
        if (!countOk) {
            reasons.append(QStringLiteral("targets:Fight.count"));
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerFightChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkFight);
    check.changesBoard = true;
    registry.add(QStringLiteral("Fight"), check);
}

} // namespace rules
