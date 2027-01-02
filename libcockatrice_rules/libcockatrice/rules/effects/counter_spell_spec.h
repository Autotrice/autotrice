// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_COUNTER_SPELL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_COUNTER_SPELL_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Counter` link read by `counter_spell_handler.cpp`.
struct CounterSpellSpec
{
    bool hasDestination = false;
    QString destination;
    int libraryPosition = 0;
    QString libraryPositionRaw;

    bool rememberSplicedOntoCounteredSpell = false;
    bool rememberTargets = false;
    bool rememberCountered = false;
    bool rememberForCounter = false;
    bool rememberCounteredSA = false;
    bool rememberCounteredCMC = false;

    [[nodiscard]] bool remembersCountered() const
    {
        return rememberTargets || rememberCountered || rememberForCounter || rememberCounteredSA;
    }

    static CounterSpellSpec parse(const ScriptAbility &ability)
    {
        CounterSpellSpec spec;
        spec.hasDestination = ability.has(QStringLiteral("Destination"));
        spec.destination =
            spec.hasDestination ? ability.param(QStringLiteral("Destination")).trimmed() : QStringLiteral("Graveyard");
        spec.libraryPositionRaw = ability.param(QStringLiteral("LibraryPosition")).trimmed();
        spec.libraryPosition = spec.libraryPositionRaw == QLatin1String("-1") ? -1 : 0;
        spec.rememberSplicedOntoCounteredSpell =
            ability.param(QStringLiteral("RememberSplicedOntoCounteredSpell")).trimmed() == QLatin1String("True");
        spec.rememberTargets = ability.param(QStringLiteral("RememberTargets")).trimmed() == QLatin1String("True");
        spec.rememberCountered = ability.param(QStringLiteral("RememberCountered")).trimmed() == QLatin1String("True");
        spec.rememberForCounter =
            ability.param(QStringLiteral("RememberForCounter")).trimmed() == QLatin1String("True");
        spec.rememberCounteredSA =
            ability.param(QStringLiteral("RememberCounteredSA")).trimmed() == QLatin1String("True");
        spec.rememberCounteredCMC =
            ability.param(QStringLiteral("RememberCounteredCMC")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const CounterSpellSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<CounterSpellSpec>(ability, &CounterSpellSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_COUNTER_SPELL_SPEC_H
