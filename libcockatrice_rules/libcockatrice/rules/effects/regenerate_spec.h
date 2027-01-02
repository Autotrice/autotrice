// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_REGENERATE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_REGENERATE_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Regenerate` / `AB$ Regenerate` link, shared by checkRegenerate() and
/// regenerate_handler.cpp.
struct RegenerateSpec
{
    bool hasValidTgts = false;
    TargetSpec validTgts;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    bool hasRegenerationAbility = false;
    QString regenerationAbility;

    bool hasRememberObjects = false;

    [[nodiscard]] bool definedIsSelf() const
    {
        return definedRaw == QLatin1String("Self");
    }

    static RegenerateSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const RegenerateSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_REGENERATE_SPEC_H
