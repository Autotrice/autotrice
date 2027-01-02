// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MULTIPLY_COUNTER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MULTIPLY_COUNTER_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ MultiplyCounter` link, shared by checkSupport() and multiply_counter_handler.cpp.
struct MultiplyCounterSpec
{
    bool hasMultiplier = false;
    int multiplier = 2;
    bool validMultiplier = true;
    bool hasCounterType = false;
    QString counterType;
    bool validCounterType = true;
    bool hasDefined = false;
    DefinedSpec defined; ///< defaults to Self when Defined$ is absent
    bool hasValidTgts = false;
    TargetSpec validTgts;

    static MultiplyCounterSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const MultiplyCounterSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MULTIPLY_COUNTER_SPEC_H
