// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DETAIN_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DETAIN_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Detain` link, shared by checkSupport() and detain_handler.cpp.
struct DetainSpec
{
    bool hasValidTgts = false;
    TargetSpec validTgts;
    bool hasDefined = false;
    DefinedSpec defined; ///< defaults to Self when Defined$ is absent or blank

    static DetainSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const DetainSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DETAIN_SPEC_H
