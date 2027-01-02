// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PREVENT_DAMAGE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PREVENT_DAMAGE_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"
#include "../defined_spec.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ PreventDamage` / `AB$ PreventDamage` / `SP$ PreventDamage` link, shared
/// by checkPreventDamage() and prevent_damage_handler.cpp.
/// Drift preserved: checkPreventDamage() requires Random$ True && PlayerChoices$ Player &&
/// CardChoices$, while prevent_damage_handler.cpp checks random == "True" && hasCardChoices &&
/// hasPlayerChoices.
struct PreventDamageSpec
{
    bool hasValidTgts = false;
    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    bool hasDividedAsYouChoose = false;
    QString dividedAsYouChooseRaw;
    std::optional<int> dividedFixed;
    std::optional<CountExpr> dividedExpr;

    bool hasPreventionSubAbility = false;
    bool hasShieldEffectTarget = false;

    bool hasRandom = false;
    QString random;
    bool hasCardChoices = false;
    QString cardChoices;
    bool hasPlayerChoices = false;
    QString playerChoices;

    QString amountRaw; ///< trimmed `Amount$`, defaulting to "1" when absent
    bool amountIsAll = false;
    std::optional<int> fixedAmount;
    std::optional<CountExpr> amountExpr;

    bool hasCombatDamage = false;
    QString combatDamage;

    bool hasInstantSpeed = false;
    QString instantSpeed;

    static PreventDamageSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const PreventDamageSpec> cached(const ScriptAbility &ability,
                                                           const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PREVENT_DAMAGE_SPEC_H
