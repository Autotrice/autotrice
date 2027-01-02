// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ETB_COUNTERS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ETB_COUNTERS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the ETB-counter replacement line keys read by `server_etb_counters.cpp`.
struct EtbCountersSpec
{
    QString validPlayer;

    static EtbCountersSpec parse(const ScriptAbility &ability)
    {
        EtbCountersSpec spec;
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EtbCountersSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EtbCountersSpec>(ability, &EtbCountersSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ETB_COUNTERS_SPEC_H
