// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COMBAT_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COMBAT_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the combat static line keys read by `server_combat.cpp`.
struct CombatLineSpec
{
    bool hasRemoveKeyword = false;
    QString validCardRaw;

    static CombatLineSpec parse(const ScriptAbility &ability)
    {
        CombatLineSpec spec;
        spec.hasRemoveKeyword = ability.has(QStringLiteral("RemoveKeyword"));
        spec.validCardRaw = ability.param(QStringLiteral("ValidCard"));
        return spec;
    }

    static std::shared_ptr<const CombatLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CombatLineSpec>(ability, &CombatLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COMBAT_LINE_SPEC_H
