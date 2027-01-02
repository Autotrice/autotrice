// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PHASES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PHASES_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the phase/phasing link keys read by `phases_handler.cpp`.
struct PhasesSpec
{
    bool hasAllValid = false;
    QString allValid;
    bool hasAnyNumber = false;
    QString atEOTRaw;
    bool hasConditionActivationLimit = false;
    QString conditionActivationLimit;
    bool hasConditionPhases = false;
    QString conditionPhasesRaw;
    bool hasDefined = false;
    QString defined;
    bool hasPhaseInOrOut = false;
    bool hasValidTgts = false;

    static PhasesSpec parse(const ScriptAbility &ability)
    {
        PhasesSpec spec;
        spec.hasAllValid = ability.has(QStringLiteral("AllValid"));
        spec.allValid = ability.param(QStringLiteral("AllValid")).trimmed();
        spec.hasAnyNumber = ability.has(QStringLiteral("AnyNumber"));
        spec.atEOTRaw = ability.param(QStringLiteral("AtEOT"));
        spec.hasConditionActivationLimit = ability.has(QStringLiteral("ConditionActivationLimit"));
        spec.conditionActivationLimit = ability.param(QStringLiteral("ConditionActivationLimit")).trimmed();
        spec.hasConditionPhases = ability.has(QStringLiteral("ConditionPhases"));
        spec.conditionPhasesRaw = ability.param(QStringLiteral("ConditionPhases"));
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasPhaseInOrOut = ability.has(QStringLiteral("PhaseInOrOut"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const PhasesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PhasesSpec>(ability, &PhasesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PHASES_SPEC_H
