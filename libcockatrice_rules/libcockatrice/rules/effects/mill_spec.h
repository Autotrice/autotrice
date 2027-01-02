// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MILL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MILL_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Mill` link (and follow-up graveyard-fetch checks) read by `mill_handler.cpp`.
struct MillSpec
{
    bool rememberMilled = false;
    bool imprint = false;
    QString originRaw;
    QString destination;

    [[nodiscard]] bool fetchesFromGraveyard() const
    {
        return originRaw.contains(QLatin1String("Graveyard")) && destination != QLatin1String("Exile");
    }

    static MillSpec parse(const ScriptAbility &ability)
    {
        MillSpec spec;
        spec.rememberMilled = ability.param(QStringLiteral("RememberMilled")).trimmed() == QLatin1String("True");
        spec.imprint = ability.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True");
        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        return spec;
    }

    static std::shared_ptr<const MillSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<MillSpec>(ability, &MillSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MILL_SPEC_H
