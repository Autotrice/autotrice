// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EMPOWER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EMPOWER_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of an `Empower` link read by `empower_handler.cpp`.
struct EmpowerSpec
{
    QString type;

    static EmpowerSpec parse(const ScriptAbility &ability)
    {
        EmpowerSpec spec;
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EmpowerSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EmpowerSpec>(ability, &EmpowerSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EMPOWER_SPEC_H
