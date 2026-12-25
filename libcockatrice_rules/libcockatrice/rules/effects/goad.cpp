// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Goad: the support side. The resolve side is game/effects/goad_handler.cpp in the network library.
//
// "Goad target creature" (CR 701.15): until the goader's next turn the creature attacks each combat if able and
// attacks a player other than the goader if able. The targeted creatures, or the permanents a Defined$ form names
// (defined_spec.h: Self, Targeted, Remembered, ChosenCard, Imprinted, Valid <selector>...); the default duration, or
// Duration$ Permanent (the goad lasts while the permanent stays on the battlefield). AsLongAsInPlay,
// AsLongAsControl and the like stay manual.

#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

QStringList checkGoad(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RememberGoaded", "NoLonger"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("Defined") || pair.first == QLatin1String("Duration");
    });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("RememberGoaded")) &&
        ability.param(QStringLiteral("RememberGoaded")).trimmed() != QLatin1String("True") &&
        ability.param(QStringLiteral("RememberGoaded")).trimmed() != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:Goad.RememberGoaded")); // a flag: True remembers, False doesn't
    }
    // NoLonger$ True ends every goad on the named permanents (the handler drops their goad buffs); it takes no
    // Duration$ and remembers nothing.
    if (ability.has(QStringLiteral("NoLonger"))) {
        if (ability.param(QStringLiteral("NoLonger")).trimmed() != QLatin1String("True") ||
            ability.has(QStringLiteral("Duration")) || ability.has(QStringLiteral("RememberGoaded"))) {
            reasons.append(QStringLiteral("param:Goad.NoLonger"));
        }
    }
    if (ability.has(QStringLiteral("Duration")) &&
        ability.param(QStringLiteral("Duration")).trimmed() != QLatin1String("Permanent")) {
        reasons.append(QStringLiteral("param:Goad.Duration"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        // A player-only target beside a readable Defined$ names the cards through that player ("goad each creature
        // target player controls"): the handler resolves Defined$ with the targeted player. Defined$ Targeted would
        // name the player itself, which Goad can't goad.
        const DefinedSpec defined = ability.has(QStringLiteral("Defined"))
                                        ? DefinedSpec::parse(ability.param(QStringLiteral("Defined")))
                                        : DefinedSpec();
        const bool playerNamesCards = target.players != TargetSpec::None && !target.hasCards && target.isSupported() &&
                                      defined.kind != DefinedSpec::Targeted &&
                                      defined.reasons(ability.api, true).isEmpty();
        if (target.players != TargetSpec::None && !playerNamesCards) {
            reasons.append(QStringLiteral("valid:Player"));
        } else if (target.players == TargetSpec::None && ability.has(QStringLiteral("Defined"))) {
            // `Defined$ Targeted` restates the link's own arrow (the handler goads the ValidTgts targets); a filtered
            // or parent form names another set, which the handler does not read beside ValidTgts.
            const DefinedSpec defined = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
            if (defined.kind != DefinedSpec::Targeted || defined.usesParentTarget() ||
                !defined.selector.source.isEmpty()) {
                reasons.append(QStringLiteral("targets:Goad.defined"));
            }
        }
    } else if (!ability.has(QStringLiteral("Defined"))) {
        reasons.append(QStringLiteral("defined:Goad"));
    } else {
        reasons.append(DefinedSpec::parse(ability.param(QStringLiteral("Defined"))).reasons(ability.api, true));
    }
    return reasons;
}

} // namespace

void registerGoadChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkGoad(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkGoad;
    check.changesBoard = true;
    registry.add(QStringLiteral("Goad"), check);
}

} // namespace rules
