// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COPY_SPELL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COPY_SPELL_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `CopySpellAbility` chain keys read by `copy_spell_handler.cpp`.
struct CopySpellSpec
{
    QString subAbility;
    bool hasValidTgts = false;
    QString validTgts;

    static CopySpellSpec parse(const ScriptAbility &ability)
    {
        CopySpellSpec spec;
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgts = ability.param(QStringLiteral("ValidTgts")).trimmed();
        return spec;
    }

    static std::shared_ptr<const CopySpellSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CopySpellSpec>(ability, &CopySpellSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COPY_SPELL_SPEC_H
