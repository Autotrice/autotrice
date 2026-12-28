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

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../replacement_spec.h"

namespace rules
{

namespace
{

QStringList checkPreventDamage(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ValidTgts",          "TargetMin",    "TargetMax",   "Amount",
                                          "DividedAsYouChoose", "InstantSpeed", "CombatDamage"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) {
        return pair.first == QLatin1String("Defined") || pair.first == QLatin1String("Amount");
    });
    // S5a: a shield follow-up (`PreventionSubAbility$` with `ShieldEffectTarget$`) runs when the shield prevents
    // damage. Only bodies the server can run are read; the rest keep the shield manual, under their own reason.
    if (ability.has(QStringLiteral("PreventionSubAbility")) || ability.has(QStringLiteral("ShieldEffectTarget"))) {
        ReplacementSpec::ShieldFollowUp followUp;
        if (svars && !ability.has(QStringLiteral("DividedAsYouChoose")) &&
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
    const bool randomRecipient =
        ability.param(QStringLiteral("Random")).trimmed() == QLatin1String("True") &&
        ability.param(QStringLiteral("PlayerChoices")).trimmed() == QLatin1String("Player") &&
        ability.has(QStringLiteral("CardChoices")) && !ability.has(QStringLiteral("ValidTgts")) &&
        !ability.has(QStringLiteral("Defined")) && !ability.has(QStringLiteral("DividedAsYouChoose")) &&
        !ability.has(QStringLiteral("PreventionSubAbility")) && !ability.has(QStringLiteral("ShieldEffectTarget")) &&
        DefinedSpec::parse(QStringLiteral("Valid ") + ability.param(QStringLiteral("CardChoices")).trimmed())
            .reasons(QStringLiteral("PreventDamage"), true)
            .isEmpty();
    if (randomRecipient) {
        rest.params.removeIf([](const QPair<QString, QString> &pair) {
            return pair.first == QLatin1String("Random") || pair.first == QLatin1String("CardChoices") ||
                   pair.first == QLatin1String("PlayerChoices");
        });
    }
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen, svars);
    const QString amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    bool ok = false;
    const int value = amount.toInt(&ok);
    if (amount == QLatin1String("All")) {
        // unchanged
    } else if (ok) {
        if (value < 1) {
            reasons.append(QStringLiteral("amount:PreventDamage"));
        }
    } else if (!svars) {
        reasons.append(QStringLiteral("amount:PreventDamage"));
    } else {
        // A computed amount: worked out once at resolve. Its own reasons (an unknown head keeps `count:<head>`).
        const CountExpr expr = CountExpr::parseAmount(amount, *svars);
        if (!expr.isSupported()) {
            reasons.append(expr.unsupported.isEmpty() ? QStringList{QStringLiteral("amount:PreventDamage")}
                                                      : expr.unsupported);
        } else if (expr.usesTarget() && !ability.has(QStringLiteral("ValidTgts"))) {
            // With ValidTgts$ the shield's target is chosen before the amount is read: the resolver counts the chosen
            // card (`Targeted$Valid Creature.Green/Plus.1`); a chosen player is no card, so a `Valid` count of it is 0.
            reasons.append(QStringLiteral("amount:PreventDamage.target"));
        }
    }
    if (ability.has(QStringLiteral("DividedAsYouChoose"))) {
        // The caster divides this total among the targets (at least 1 each). "All" can't be divided, and a total that
        // reads the target can't be worked out before the targets are known.
        const QString divided = ability.param(QStringLiteral("DividedAsYouChoose")).trimmed();
        bool literal = false;
        const int total = divided.toInt(&literal);
        bool bad =
            !ability.has(QStringLiteral("ValidTgts")) || amount == QLatin1String("All") || (literal && total < 1);
        if (!literal && !bad) {
            const CountExpr expr = svars ? CountExpr::parseAmount(divided, *svars) : CountExpr();
            bad = !svars || !expr.isSupported() || expr.usesTarget();
        }
        const QString reason = QStringLiteral("param:PreventDamage.DividedAsYouChoose");
        if (bad && !reasons.contains(reason)) {
            reasons.append(reason);
        }
    }
    if (ability.has(QStringLiteral("CombatDamage")) &&
        (ability.param(QStringLiteral("CombatDamage")).trimmed() != QLatin1String("True") ||
         ability.has(QStringLiteral("DividedAsYouChoose")))) {
        // `CombatDamage$ True` makes a combat-only shield; the divided form keeps the all-damage shield.
        reasons.append(QStringLiteral("param:PreventDamage.CombatDamage"));
    }
    if (ability.has(QStringLiteral("InstantSpeed")) &&
        ability.param(QStringLiteral("InstantSpeed")).trimmed() != QLatin1String("True")) {
        // CHOOSE-TYPE-SPELLS: InstantSpeed$ is a timing hint; the activation gate already lets an activated ability
        // be used at instant speed, so only the True form says anything the server reads.
        reasons.append(QStringLiteral("param:PreventDamage.InstantSpeed"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:PreventDamage.defined"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        // The subject forms the handler plans a shield for: the source (or the permanent it is attached to), the
        // caster, and every card or player a Valid selector names. A Combined value may mix them
        // (`Valid Creature & Player`); its player parts must be the words the resolver always knows.
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        const DefinedSpec spec = DefinedSpec::parse(defined);
        auto readsPlayer = [](const QString &who) {
            const PlayerSpec::Kind kind = PlayerSpec::parse(who).kind;
            return kind == PlayerSpec::Kind::You || kind == PlayerSpec::Kind::Each ||
                   kind == PlayerSpec::Kind::Opponents;
        };
        bool ok = defined == QLatin1String("Self") || defined == QLatin1String("You") ||
                  defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped");
        if (!ok && spec.kind == DefinedSpec::ValidCards) {
            ok = spec.reasons(QStringLiteral("PreventDamage"), true).isEmpty();
        } else if (!ok && spec.kind == DefinedSpec::Combined) {
            ok = true;
            for (const DefinedSpec &part : spec.parts) {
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
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkPreventDamage(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkPreventDamage;
    check.changesBoard = true;
    registry.add(QStringLiteral("PreventDamage"), check);
}

} // namespace rules
