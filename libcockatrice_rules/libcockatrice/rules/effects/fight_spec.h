// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_FIGHT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_FIGHT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the fight/excess-damage link keys read by `fight_handler.cpp` and `resolve_segment.cpp`.
struct FightSpec
{
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    QString excessSVar;
    QString excessSVarCondition;
    QString replaceDyingDefined;
    QString targetMin;
    bool hasValidTgts = false;
    bool hasAddKeyword = false;
    QString addKeywordRaw;
    QString affectedRaw;

    [[nodiscard]] QString definedRawOr(const QString &fallback) const
    {
        return hasDefined ? definedRaw : fallback;
    }

    static FightSpec parse(const ScriptAbility &ability)
    {
        FightSpec spec;
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.excessSVar = ability.param(QStringLiteral("ExcessSVar")).trimmed();
        spec.excessSVarCondition = ability.param(QStringLiteral("ExcessSVarCondition")).trimmed();
        spec.replaceDyingDefined = ability.param(QStringLiteral("ReplaceDyingDefined")).trimmed();
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.addKeywordRaw = ability.param(QStringLiteral("AddKeyword"));
        spec.affectedRaw = ability.param(QStringLiteral("Affected"));
        return spec;
    }

    static std::shared_ptr<const FightSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<FightSpec>(ability, &FightSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_FIGHT_SPEC_H
