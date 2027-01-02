// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COMBAT_RESTRICTIONS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COMBAT_RESTRICTIONS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the combat restriction line keys read by `server_combat_restrictions.cpp`.
struct CombatRestrictionsSpec
{
    bool hasAddStaticAbility = false;
    bool hasGoad = false;
    bool hasMustAttack = false;
    bool hasSecondary = false;
    QString validBlocker;
    QString validKeyword;

    static CombatRestrictionsSpec parse(const ScriptAbility &ability)
    {
        CombatRestrictionsSpec spec;
        spec.hasAddStaticAbility = ability.has(QStringLiteral("AddStaticAbility"));
        spec.hasGoad = ability.has(QStringLiteral("Goad"));
        spec.hasMustAttack = ability.has(QStringLiteral("MustAttack"));
        spec.hasSecondary = ability.has(QStringLiteral("Secondary"));
        spec.validBlocker = ability.param(QStringLiteral("ValidBlocker")).trimmed();
        spec.validKeyword = ability.param(QStringLiteral("ValidKeyword")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CombatRestrictionsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CombatRestrictionsSpec>(ability, &CombatRestrictionsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COMBAT_RESTRICTIONS_SPEC_H
