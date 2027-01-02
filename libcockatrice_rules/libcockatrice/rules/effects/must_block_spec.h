// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MUST_BLOCK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MUST_BLOCK_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ MustBlock` / `SP$ MustBlock` / `AB$ MustBlock` link, shared by
/// checkMustBlock() and must_block_handler.cpp.
struct MustBlockSpec
{
    bool hasValidTgts = false;
    TargetSpec validTgts;
    QString targetMin;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    bool hasDefinedAttacker = false;
    QString definedAttackerRaw;
    DefinedSpec definedAttacker;

    bool blockAllDefined = false;

    bool hasChoices = false;
    QString choicesRaw;
    ValidSelector choicesSelector;
    QString chooser;
    bool chooserIsDefending = false;

    bool hasDuration = false;
    QString duration;
    bool untilEndOfCombat = false;

    static MustBlockSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const MustBlockSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MUST_BLOCK_SPEC_H
