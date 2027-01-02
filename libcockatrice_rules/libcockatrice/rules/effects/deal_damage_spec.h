// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DEAL_DAMAGE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DEAL_DAMAGE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DealDamage` / `DamageAll` link read by `deal_damage_handler.cpp`.
struct DealDamageSpec
{
    QString damageSource;
    bool hasDivideEvenly = false;
    bool hasDividedAsYouChoose = false;
    bool hasDividerOnResolution = false;

    QString excessDamage;
    QString excessDamageCondition;
    QString excessSVar;
    QString excessSVarCondition;

    bool noPrevention = false;
    QString numDmg;
    std::optional<int> fixedNumDmg;
    bool numDmgIsTargetedPlayerCardsDrawn = false;

    bool relativeTarget = false;
    bool rememberAmount = false;
    bool rememberDamaged = false;
    bool rememberRedirectedExcess = false;

    QString replaceDyingCondition;
    QString replaceDyingDefined;

    bool hasValidCards = false;
    QString validCardsRaw;
    bool hasValidPlayers = false;
    QString validPlayers;

    static DealDamageSpec parse(const ScriptAbility &ability)
    {
        DealDamageSpec spec;
        spec.damageSource = ability.param(QStringLiteral("DamageSource")).trimmed();
        spec.hasDivideEvenly = ability.has(QStringLiteral("DivideEvenly"));
        spec.hasDividedAsYouChoose = ability.has(QStringLiteral("DividedAsYouChoose"));
        spec.hasDividerOnResolution = ability.has(QStringLiteral("DividerOnResolution"));

        spec.excessDamage = ability.param(QStringLiteral("ExcessDamage")).trimmed();
        spec.excessDamageCondition = ability.param(QStringLiteral("ExcessDamageCondition")).trimmed();
        spec.excessSVar = ability.param(QStringLiteral("ExcessSVar")).trimmed();
        spec.excessSVarCondition = ability.param(QStringLiteral("ExcessSVarCondition")).trimmed();

        spec.noPrevention = ability.param(QStringLiteral("NoPrevention")).trimmed() == QLatin1String("True");
        spec.numDmg = ability.param(QStringLiteral("NumDmg")).trimmed();
        bool ok = false;
        const int amount = spec.numDmg.toInt(&ok);
        if (ok) {
            spec.fixedNumDmg = amount;
        }
        spec.numDmgIsTargetedPlayerCardsDrawn = spec.numDmg == QLatin1String("TargetedPlayer$CardsDrawn");

        spec.relativeTarget = ability.param(QStringLiteral("RelativeTarget")).trimmed() == QLatin1String("True");
        spec.rememberAmount = ability.param(QStringLiteral("RememberAmount")).trimmed() == QLatin1String("True");
        spec.rememberDamaged = ability.param(QStringLiteral("RememberDamaged")).trimmed() == QLatin1String("True");
        spec.rememberRedirectedExcess =
            ability.param(QStringLiteral("RememberRedirectedExcess")).trimmed() == QLatin1String("True");

        spec.replaceDyingCondition = ability.param(QStringLiteral("ReplaceDyingCondition")).trimmed();
        spec.replaceDyingDefined = ability.param(QStringLiteral("ReplaceDyingDefined")).trimmed();

        spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
        if (spec.hasValidCards) {
            spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        }
        spec.hasValidPlayers = ability.has(QStringLiteral("ValidPlayers"));
        if (spec.hasValidPlayers) {
            spec.validPlayers = ability.param(QStringLiteral("ValidPlayers")).trimmed();
        }
        return spec;
    }

    static std::shared_ptr<const DealDamageSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DealDamageSpec>(ability, &DealDamageSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DEAL_DAMAGE_SPEC_H
