// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_AIRBEND_SPEC_H
#define COCKATRICE_RULES_EFFECTS_AIRBEND_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Airbend` link, shared by checkSupport() and airbend_handler.cpp.
struct AirbendSpec
{
    enum class TgtZone
    {
        Battlefield,
        Stack
    };

    bool hasValidTgts = false;
    TargetSpec validTgts;
    bool hasDefined = false;
    DefinedSpec defined; ///< defaults to Self when Defined$ is absent or blank
    bool hasTgtZone = false;
    QList<TgtZone> tgtZones;
    QStringList invalidTgtZones; ///< trimmed TgtZone$ entries that are neither Battlefield nor Stack

    /// Origin$ value for the equivalent ChangeZone exile link ("Battlefield" when no valid TgtZone$ was given).
    [[nodiscard]] QString exileOrigin() const;

    static AirbendSpec parse(const ScriptAbility &link);
    static std::shared_ptr<const AirbendSpec> cached(const ScriptAbility &link);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_AIRBEND_SPEC_H
