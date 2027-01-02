// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_AMASS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_AMASS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of an `Amass` link read by `amass_handler.cpp`.
struct AmassSpec
{
    QString defined;
    bool rememberAmass = false;
    QString type;

    static AmassSpec parse(const ScriptAbility &ability)
    {
        AmassSpec spec;
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.rememberAmass = ability.param(QStringLiteral("RememberAmass")).trimmed() == QLatin1String("True");
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        return spec;
    }

    static std::shared_ptr<const AmassSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<AmassSpec>(ability, &AmassSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_AMASS_SPEC_H
