// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COMBAT_BLOCK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COMBAT_BLOCK_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `BecomesBlocked` / `Block` link read by `combat_block_handler.cpp`.
struct CombatBlockSpec
{
    bool hasDefined = false;
    QString defined;
    bool hasDefinedAttacker = false;
    QString definedAttacker;
    bool hasDefinedBlocker = false;
    QString definedBlocker;
    bool rememberTargets = false;
    QString targetMin;
    bool hasValidTgts = false;

    static CombatBlockSpec parse(const ScriptAbility &ability)
    {
        CombatBlockSpec spec;
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedAttacker = ability.has(QStringLiteral("DefinedAttacker"));
        spec.definedAttacker = ability.param(QStringLiteral("DefinedAttacker")).trimmed();
        spec.hasDefinedBlocker = ability.has(QStringLiteral("DefinedBlocker"));
        spec.definedBlocker = ability.param(QStringLiteral("DefinedBlocker")).trimmed();
        spec.rememberTargets = ability.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
        spec.targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const CombatBlockSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CombatBlockSpec>(ability, &CombatBlockSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COMBAT_BLOCK_SPEC_H
