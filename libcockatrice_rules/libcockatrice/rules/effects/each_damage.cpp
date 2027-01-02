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

#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "each_damage_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

EachDamageSpec EachDamageSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    EachDamageSpec spec;
    spec.hasDefinedDamagers = ability.has(QStringLiteral("DefinedDamagers"));
    spec.definedDamagersRaw = ability.param(QStringLiteral("DefinedDamagers")).trimmed();
    spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
    spec.validCardsRaw = ability.param(QStringLiteral("ValidCards")).trimmed();
    spec.damagerSpec =
        spec.hasDefinedDamagers ? spec.definedDamagersRaw : QStringLiteral("Valid ") + spec.validCardsRaw;

    spec.hasEachToItself = ability.has(QStringLiteral("EachToItself"));
    spec.eachToItselfRaw = ability.param(QStringLiteral("EachToItself")).trimmed();
    spec.hasToEachOther = ability.has(QStringLiteral("ToEachOther"));
    spec.toEachOtherRaw = ability.param(QStringLiteral("ToEachOther")).trimmed();

    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
    if (spec.hasValidTgts) {
        spec.validTgts = TargetSpec::parse(spec.validTgtsRaw);
    }
    spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();

    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    if (spec.hasDefined) {
        spec.definedPlayer = PlayerSpec::parse(spec.definedRaw);
        spec.definedIsPlayerRecipient = spec.definedPlayer.kind == PlayerSpec::Kind::You ||
                                        spec.definedPlayer.kind == PlayerSpec::Kind::Opponents ||
                                        spec.definedPlayer.kind == PlayerSpec::Kind::TargetedPlayer;
    }

    spec.numDmgRaw = ability.param(QStringLiteral("NumDmg")).trimmed();
    bool integer = false;
    const int fixed = spec.numDmgRaw.toInt(&integer);
    if (integer) {
        spec.fixedNumDmg = fixed;
        spec.numDmgSupported = true;
    } else if (spec.numDmgRaw == QLatin1String("Count$CardPower") ||
               spec.numDmgRaw == QLatin1String("Count$CardToughness")) {
        spec.numDmgSupported = true;
    } else if (svars) {
        CountExpr expr = CountExpr::parseAmount(spec.numDmgRaw, *svars);
        spec.numDmgSupported = expr.isSupported();
        spec.numDmgExpr = std::move(expr);
    }
    return spec;
}

std::shared_ptr<const EachDamageSpec> EachDamageSpec::cached(const ScriptAbility &ability,
                                                             const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<EachDamageSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return EachDamageSpec::parse(item, map);
        });
}

namespace
{

/// Sarkhan the Mad: `ValidTgts$ Player,Planeswalker` (or Battle): a player or one of those permanents, which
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
    const std::shared_ptr<const EachDamageSpec> spec = EachDamageSpec::cached(ability, svars);
    const QString api = QStringLiteral("EachDamage");

    if (spec->hasToEachOther) {
        // The damagers are the two targeted creatures themselves.
        if ((spec->toEachOtherRaw != QLatin1String("True") && spec->toEachOtherRaw != QLatin1String("Targeted")) ||
            spec->hasDefinedDamagers || spec->hasValidCards || spec->hasEachToItself || spec->hasDefined ||
            !spec->hasValidTgts) {
            reasons.append(QStringLiteral("param:EachDamage.ToEachOther"));
        } else if (spec->validTgts.players != TargetSpec::None) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefinedDamagers == spec->hasValidCards) {
        reasons.append(QStringLiteral("defined:EachDamage.damagers"));
    }
    if (spec->hasDefinedDamagers && !spec->hasToEachOther) {
        reasons.append(DefinedSpec::parse(spec->definedDamagersRaw).reasons(api, true));
    }

    if (spec->hasToEachOther) {
        // checked above
    } else if (spec->hasEachToItself) {
        if (spec->eachToItselfRaw != QLatin1String("True") || !spec->hasValidCards || spec->hasValidTgts ||
            spec->hasDefined) {
            reasons.append(QStringLiteral("param:EachDamage.EachToItself"));
        }
    } else if (spec->hasValidTgts) {
        // `Defined$ Targeted` names the very card the arrow chose (each_damage_handler reads ctx.targets);
        // any other Defined$ beside ValidTgts$ names a second subject the handler would ignore.
        if (spec->hasDefined && spec->definedRaw != QLatin1String("Targeted")) {
            reasons.append(QStringLiteral("targets:EachDamage.defined"));
        } else if (spec->validTgts.players != TargetSpec::None &&
                   (!playerOrWalkerTargets(spec->validTgts) || spec->validTgts.activeOnly)) {
            reasons.append(QStringLiteral("valid:Player"));
        }
    } else if (spec->hasDefined) {
        if (spec->definedIsPlayerRecipient) {
            // a player recipient; the server resolves it
        } else {
            reasons.append(DefinedSpec::parse(spec->definedRaw).reasons(api, true));
        }
    } else {
        reasons.append(QStringLiteral("defined:EachDamage.recipients"));
    }

    if (!spec->numDmgSupported) {
        reasons.append(QStringLiteral("expr:EachDamage.NumDmg"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerEachDamageChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkEachDamage);
    check.changesBoard = true;
    registry.add(QStringLiteral("EachDamage"), check);
}

} // namespace rules
