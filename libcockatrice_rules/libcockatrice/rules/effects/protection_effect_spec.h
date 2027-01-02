// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PROTECTION_EFFECT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PROTECTION_EFFECT_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../protection_choices.h"
#include "../target_spec.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ Protection` / `AB$ Protection` / `SP$ Protection` link, shared by
/// checkProtection() and protection_handler.cpp. Named ProtectionEffectSpec to avoid colliding with
/// `rules::ProtectionSpec` in `rules/protection_spec.h`.
struct ProtectionEffectSpec
{
    enum class GainsKind
    {
        Invalid,
        Choice,
        ChosenColor,
        Defined,
        Fixed,
    };

    bool hasDuration = false;
    QString duration;
    bool isPermanent = false;

    bool hasChoser = false;
    QString choser;
    bool choserIsController = false;

    bool hasValidTgts = false;
    TargetSpec validTgts;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;

    QString gainsRaw;
    GainsKind gainsKind = GainsKind::Invalid;
    DefinedSpec gainsDefined;
    QStringList fixedQualities;

    QString choicesRaw;
    QList<ProtectionChoice> parsedChoices;
    bool choicesValid = false;

    static ProtectionEffectSpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const ProtectionEffectSpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PROTECTION_EFFECT_SPEC_H
