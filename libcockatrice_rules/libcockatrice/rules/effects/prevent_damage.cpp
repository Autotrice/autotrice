// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// PreventDamage: the support side. The resolve side is game/effects/prevent_damage_handler.cpp in the network
// library. A prevention shield ("prevent the next N damage that would be dealt to target creature this turn") on the
// ability's own permanent, one targeted permanent or one targeted player (keyed with card id -1). The amount is an
// integer from 1 up, `All`, or an SVar count the server works out once when the effect resolves (a count of 0 makes no
// shield). A count that reads the target stays manual. A divided shield (DividedAsYouChoose$ N over several targets)
// is read: the caster splits N among the targets, at least 1 each. A follow-up (PreventionSubAbility$ with
// ShieldEffectTarget$) is read only when it is a body the server can run (life gain, counters); see
// ReplacementSpec::ShieldFollowUp.

#include "../check_context.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../replacement_spec.h"
#include "effect_spec_cache.h"
#include "prevent_damage_spec.h"

namespace rules
{

PreventDamageSpec PreventDamageSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    PreventDamageSpec spec;
    spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
    spec.hasDefined = ability.has(QStringLiteral("Defined"));
    spec.definedRaw = ability.param(QStringLiteral("Defined")).trimmed();
    if (spec.hasDefined) {
        spec.defined = DefinedSpec::parse(spec.definedRaw);
    }
    spec.hasDividedAsYouChoose = ability.has(QStringLiteral("DividedAsYouChoose"));
    if (spec.hasDividedAsYouChoose) {
        spec.dividedAsYouChooseRaw = ability.param(QStringLiteral("DividedAsYouChoose")).trimmed();
        bool literal = false;
        const int total = spec.dividedAsYouChooseRaw.toInt(&literal);
        if (literal) {
            spec.dividedFixed = total;
        } else if (svars) {
            spec.dividedExpr = CountExpr::parseAmount(spec.dividedAsYouChooseRaw, *svars);
        }
    }
    spec.hasPreventionSubAbility = ability.has(QStringLiteral("PreventionSubAbility"));
    spec.hasShieldEffectTarget = ability.has(QStringLiteral("ShieldEffectTarget"));

    spec.hasRandom = ability.has(QStringLiteral("Random"));
    spec.random = ability.param(QStringLiteral("Random")).trimmed();
    spec.hasCardChoices = ability.has(QStringLiteral("CardChoices"));
    spec.cardChoices = ability.param(QStringLiteral("CardChoices")).trimmed();
    spec.hasPlayerChoices = ability.has(QStringLiteral("PlayerChoices"));
    spec.playerChoices = ability.param(QStringLiteral("PlayerChoices")).trimmed();

    spec.amountRaw = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    spec.amountIsAll = spec.amountRaw == QLatin1String("All");
    if (!spec.amountIsAll) {
        bool ok = false;
        const int value = spec.amountRaw.toInt(&ok);
        if (ok) {
            spec.fixedAmount = value;
        } else if (svars) {
            spec.amountExpr = CountExpr::parseAmount(spec.amountRaw, *svars);
        }
    }
    spec.hasCombatDamage = ability.has(QStringLiteral("CombatDamage"));
    spec.combatDamage = ability.param(QStringLiteral("CombatDamage")).trimmed();
    spec.hasInstantSpeed = ability.has(QStringLiteral("InstantSpeed"));
    spec.instantSpeed = ability.param(QStringLiteral("InstantSpeed")).trimmed();
    return spec;
}

std::shared_ptr<const PreventDamageSpec> PreventDamageSpec::cached(const ScriptAbility &ability,
                                                                   const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<PreventDamageSpec>(
        ability, svars, false, [](const ScriptAbility &item, const QMap<QString, QString> *map, bool) {
            return PreventDamageSpec::parse(item, map);
        });
}

namespace
{

QStringList checkPreventDamage(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",          "TargetMin",    "TargetMax",   "Amount",
                                          "DividedAsYouChoose", "InstantSpeed", "CombatDamage"};
    const std::shared_ptr<const PreventDamageSpec> spec = PreventDamageSpec::cached(ability, svars);
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("Defined") || pair.first == QLatin1String("Amount");
    });
    // A shield follow-up (`PreventionSubAbility$` with `ShieldEffectTarget$`) runs when the shield prevents
    // damage. Only bodies the server can run are read; the rest keep the shield manual, under their own reason.
    if (spec->hasPreventionSubAbility || spec->hasShieldEffectTarget) {
        ReplacementSpec::ShieldFollowUp followUp;
        if (svars && !spec->hasDividedAsYouChoose &&
            ReplacementSpec::ShieldFollowUp::parse(ability, *svars, followUp)) {
            rest.params.removeIf([](const QPair<QString, QString> &pair) {
                return pair.first == QLatin1String("PreventionSubAbility") ||
                       pair.first == QLatin1String("ShieldEffectTarget");
            });
        }
    }
    // A random recipient (`Random$ True | CardChoices$ <Valid> | PlayerChoices$ Player`): the server picks one
    // battlefield permanent the selector names or any player. Only that exact trio is read; other mixes keep their own
    // reasons.
    const bool randomRecipient = spec->random == QLatin1String("True") &&
                                 spec->playerChoices == QLatin1String("Player") && spec->hasCardChoices &&
                                 !spec->hasValidTgts && !spec->hasDefined && !spec->hasDividedAsYouChoose &&
                                 !spec->hasPreventionSubAbility && !spec->hasShieldEffectTarget &&
                                 DefinedSpec::parse(QStringLiteral("Valid ") + spec->cardChoices)
                                     .reasons(QStringLiteral("PreventDamage"), true)
                                     .isEmpty();
    if (randomRecipient) {
        rest.params.removeIf([](const QPair<QString, QString> &pair) {
            return pair.first == QLatin1String("Random") || pair.first == QLatin1String("CardChoices") ||
                   pair.first == QLatin1String("PlayerChoices");
        });
    }
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    if (spec->amountIsAll) {
        // unchanged
    } else if (spec->fixedAmount) {
        if (*spec->fixedAmount < 1) {
            reasons.append(QStringLiteral("amount:PreventDamage"));
        }
    } else if (!svars || !spec->amountExpr) {
        reasons.append(QStringLiteral("amount:PreventDamage"));
    } else {
        // A computed amount: worked out once at resolve. Its own reasons (an unknown head keeps `count:<head>`).
        const CountExpr &expr = *spec->amountExpr;
        if (!expr.isSupported()) {
            reasons.append(expr.unsupported.isEmpty() ? QStringList{QStringLiteral("amount:PreventDamage")}
                                                      : expr.unsupported);
        } else if (expr.usesTarget() && !spec->hasValidTgts) {
            // With ValidTgts$ the shield's target is chosen before the amount is read: the resolver counts the chosen
            // card (`Targeted$Valid Creature.Green/Plus.1`); a chosen player is no card, so a `Valid` count of it is 0.
            reasons.append(QStringLiteral("amount:PreventDamage.target"));
        }
    }
    if (spec->hasDividedAsYouChoose) {
        // The caster divides this total among the targets (at least 1 each). "All" can't be divided, and a total that
        // reads the target can't be worked out before the targets are known.
        bool bad = !spec->hasValidTgts || spec->amountIsAll || (spec->dividedFixed && *spec->dividedFixed < 1);
        if (!spec->dividedFixed && !bad) {
            bad = !svars || !spec->dividedExpr || !spec->dividedExpr->isSupported() || spec->dividedExpr->usesTarget();
        }
        const QString reason = QStringLiteral("param:PreventDamage.DividedAsYouChoose");
        if (bad && !reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    if (spec->hasCombatDamage && (spec->combatDamage != QLatin1String("True") || spec->hasDividedAsYouChoose)) {
        // `CombatDamage$ True` makes a combat-only shield; the divided form keeps the all-damage shield.
        reasons.append(QStringLiteral("param:PreventDamage.CombatDamage"));
    }
    if (spec->hasInstantSpeed && spec->instantSpeed != QLatin1String("True")) {
        // InstantSpeed$ is a timing hint; the activation gate already lets an activated ability
        // be used at instant speed, so only the True form says anything the server reads.
        reasons.append(QStringLiteral("param:PreventDamage.InstantSpeed"));
    }
    if (spec->hasValidTgts) {
        if (spec->hasDefined) {
            reasons.append(QStringLiteral("targets:PreventDamage.defined"));
        }
    } else if (spec->hasDefined) {
        // The subject forms the handler plans a shield for: the source (or the permanent it is attached to), the
        // caster, and every card or player a Valid selector names. A Combined value may mix them
        // (`Valid Creature & Player`); its player parts must be the words the resolver always knows.
        const QString &defined = spec->definedRaw;
        const DefinedSpec &definedSpec = spec->defined;
        auto readsPlayer = [](const QString &who) {
            const PlayerSpec::Kind kind = PlayerSpec::parse(who).kind;
            return kind == PlayerSpec::Kind::You || kind == PlayerSpec::Kind::Each ||
                   kind == PlayerSpec::Kind::Opponents;
        };
        bool ok = defined == QLatin1String("Self") || defined == QLatin1String("You") ||
                  defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped");
        if (!ok && definedSpec.kind == DefinedSpec::ValidCards) {
            ok = definedSpec.reasons(QStringLiteral("PreventDamage"), true).isEmpty();
        } else if (!ok && definedSpec.kind == DefinedSpec::Combined) {
            ok = true;
            for (const DefinedSpec &part : definedSpec.parts) {
                ok = ok && (part.kind == DefinedSpec::PlayerPart
                                ? readsPlayer(part.form)
                                : part.kind == DefinedSpec::ValidCards &&
                                      part.reasons(QStringLiteral("PreventDamage"), true).isEmpty());
            }
        }
        if (!ok) {
            reasons.append(QStringLiteral("defined:PreventDamage"));
        }
    }
    return reasons;
}

} // namespace

void registerPreventDamageChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = listCheck(checkPreventDamage);
    check.changesBoard = true;
    registry.add(QStringLiteral("PreventDamage"), check);
}

} // namespace rules
