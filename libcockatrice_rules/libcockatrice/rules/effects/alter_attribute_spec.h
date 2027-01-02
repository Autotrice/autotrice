// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ALTER_ATTRIBUTE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ALTER_ATTRIBUTE_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of an `AlterAttribute` link, shared by alter_attribute.cpp and
/// alter_attribute_handler.cpp.
struct AlterAttributeSpec
{
    QString attributes;

    bool hasActivate = false;
    QString activateValue;
    bool activateTrue = false;
    bool activateFalse = false;

    bool hasValidTgts = false;
    TargetSpec validTgts;
    QString targetMin;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    QString rememberAltered;

    static AlterAttributeSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const AlterAttributeSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ALTER_ATTRIBUTE_SPEC_H
