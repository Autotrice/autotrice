// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// EachDamage: the support side. The resolve side is game/effects/each_damage_handler.cpp in the network library.
//
// "Each of these creatures deals damage equal to its power to that creature" (a one-sided fight). The damagers are
// `DefinedDamagers$` (ParentTarget, Targeted, Self, `Valid <selector>`, Remembered, ...) or `ValidCards$` (a selector
// over the battlefield); the recipients are the link's target (`ValidTgts$`) or `Defined$` cards, or with
// `EachToItself$ True` each damager itself. `NumDmg$` is a number, `Count$CardPower` / `Count$CardToughness` (each
// damager's own) or an amount the server works out. A recipient may also be a player: `ValidTgts$ Player` /
// `Opponent`, or `Defined$ You` / `Opponent` / `TargetedPlayer`. `ToEachOther$ True` (or `Targeted`) with two targeted
// creatures has each deal its damage to the other. A planeswalker or battle recipient takes loyalty or defense
// counter loss instead of marked damage (CR 120.3c, 120.3h). The other forms stay manual.

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"

namespace rules
{

namespace
{

/// t8-844 (Sarkhan the Mad): `ValidTgts$ Player,Planeswalker` (or Battle): a player or one of those permanents, which
/// the handler splits into a life loss and a counter loss. Any other mix of players and cards stays manual.
bool playerOrWalkerTargets(const TargetSpec &spec)
{
    if (spec.players == TargetSpec::None) {
        return false;
    }
    if (!spec.hasCards) {
        return true;
    }
    if (spec.cardTerms.isEmpty()) {
        return false;
    }
    for (const QString &term : spec.cardTerms) {
        if (term != QLatin1String("Planeswalker") && term != QLatin1String("Battle")) {
            return false;
        }
    }
    return true;
}

QStringList checkEachDamage(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",  "TargetMin",    "TargetMax",  "TargetUnique",
                                          "ValidCards", "EachToItself", "ToEachOther"};
    static const QSet<QString> mine = {"Defined", "DefinedDamagers", "NumDmg"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return mine.contains(pair.first); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    const QString api = QStringLiteral("EachDamage");

    const bool hasDamagers = ability.has(QStringLiteral("DefinedDamagers"));
    const bool hasValidCards = ability.has(QStringLiteral("ValidCards"));
    const bool eachOther = ability.has(QStringLiteral("ToEachOther"));
    if (eachOther) {
        // The damagers are the two targeted creatures themselves.
        const QString form = ability.param(QStringLiteral("ToEachOther")).trimmed();
        if ((form != QLatin1String("True") && form != QLatin1String("Targeted")) || hasDamagers || hasValidCards ||
            ability.has(QStringLiteral("EachToItself")) || ability.has(QStringLiteral("Defined")) ||
            !ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("param:EachDamage.ToEachOther"));
        } else if (const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
                   spec.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (hasDamagers == hasValidCards) {
        reasons.append(QStringLiteral("defined:EachDamage.damagers"));
    }
    if (hasDamagers && !eachOther) {
        reasons.append(
            DefinedSpec::parse(ability.param(QStringLiteral("DefinedDamagers")).trimmed()).reasons(api, true));
    }

    const QString itself = ability.param(QStringLiteral("EachToItself")).trimmed();
    if (eachOther) {
        // checked above
    } else if (ability.has(QStringLiteral("EachToItself"))) {
        if (itself != QLatin1String("True") || !hasValidCards || ability.has(QStringLiteral("ValidTgts")) ||
            ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("param:EachDamage.EachToItself"));
        }
    } else if (ability.has(QStringLiteral("ValidTgts"))) {
        // t8-023: `Defined$ Targeted` names the very card the arrow chose (each_damage_handler reads ctx.targets);
        // any other Defined$ beside ValidTgts$ names a second subject the handler would ignore.
        if (ability.has(QStringLiteral("Defined")) &&
            ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:EachDamage.defined"));
        } else if (const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
                   spec.players != TargetSpec::None && (!playerOrWalkerTargets(spec) || spec.activeOnly)) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        const PlayerSpec::Kind kind = PlayerSpec::parse(defined).kind;
        if (kind == PlayerSpec::Kind::You || kind == PlayerSpec::Kind::Opponents ||
            kind == PlayerSpec::Kind::TargetedPlayer) {
            // a player recipient; the server resolves it
        } else {
            reasons.append(DefinedSpec::parse(defined).reasons(api, true));
        }
    } else {
        reasons.append(QStringLiteral("defined:EachDamage.recipients"));
    }

    const QString amount = ability.param(QStringLiteral("NumDmg")).trimmed();
    bool integer = false;
    amount.toInt(&integer);
    if (!integer && amount != QLatin1String("Count$CardPower") && amount != QLatin1String("Count$CardToughness") &&
        !(svars && CountExpr::parseAmount(amount, *svars).isSupported())) {
        reasons.append(QStringLiteral("expr:EachDamage.NumDmg"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerEachDamageChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.checkWithSvars = checkEachDamage;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkEachDamage(ability, playerChosen, nullptr);
    };
    check.changesBoard = true;
    registry.add(QStringLiteral("EachDamage"), check);
}

} // namespace rules
