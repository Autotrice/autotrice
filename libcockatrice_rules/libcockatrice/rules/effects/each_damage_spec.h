// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EACH_DAMAGE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EACH_DAMAGE_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../player_spec.h"
#include "../target_spec.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ EachDamage` / `SP$ EachDamage` link, shared by checkEachDamage() and
/// each_damage_handler.cpp.
/// Drift preserved: checkEachDamage() validates EachToItself$ == "True" and ToEachOther$ in
/// {"True", "Targeted"}, while each_damage_handler.cpp only checks key presence.
struct EachDamageSpec
{
    bool hasDefinedDamagers = false;
    QString definedDamagersRaw;
    bool hasValidCards = false;
    QString validCardsRaw;
    QString damagerSpec;

    bool hasEachToItself = false;
    QString eachToItselfRaw;

    bool hasToEachOther = false;
    QString toEachOtherRaw;

    bool hasValidTgts = false;
    QString validTgtsRaw;
    TargetSpec validTgts;
    QString targetMin;

    bool hasDefined = false;
    QString definedRaw;
    PlayerSpec definedPlayer;
    bool definedIsPlayerRecipient = false;

    QString numDmgRaw;
    std::optional<int> fixedNumDmg;
    std::optional<CountExpr> numDmgExpr;
    bool numDmgSupported = false;

    static EachDamageSpec parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const EachDamageSpec> cached(const ScriptAbility &ability,
                                                        const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EACH_DAMAGE_SPEC_H
