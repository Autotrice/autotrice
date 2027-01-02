// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_CHANGE_X_SPEC_H
#define COCKATRICE_RULES_EFFECTS_CHANGE_X_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `ChangeX` link read by `change_x_handler.cpp`.
struct ChangeXSpec
{
    QString value;

    static ChangeXSpec parse(const ScriptAbility &ability)
    {
        ChangeXSpec spec;
        spec.value = ability.param(QStringLiteral("Value")).trimmed();
        return spec;
    }

    static std::shared_ptr<const ChangeXSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ChangeXSpec>(ability, &ChangeXSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_CHANGE_X_SPEC_H
