// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_TARGET_ONLY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_TARGET_ONLY_SPEC_H

#include "../card_script.h"
#include "../defined_spec.h"
#include "../player_spec.h"
#include "../target_spec.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `DB$ TargetOnly` / `SP$ TargetOnly` link, shared by checkTargetOnly() and
/// target_only_handler.cpp.
struct TargetOnlySpec
{
    bool hasValidTgts = false;
    QString validTgtsRaw;
    bool targetsAnyPlayer = false;

    bool hasDefined = false;
    QString definedRaw;
    DefinedSpec defined;
    bool definedIsBareYou = false;

    bool hasChoices = false;
    QString choices;

    bool hasOrigin = false;
    QString origin;

    bool hasTgtZone = false;
    TargetZones targetZones;

    bool hasRememberTargets = false;
    QString rememberTargets;

    bool hasRememberObjects = false;
    QString rememberObjects;

    bool hasImprintCards = false;
    QString imprintCards;

    bool hasStaticAbilities = false;
    QString staticAbilitiesRaw;
    QStringList staticAbilityNames;
    int staticAbilityRawCount = 0;

    static TargetOnlySpec parse(const ScriptAbility &ability);
    static std::shared_ptr<const TargetOnlySpec> cached(const ScriptAbility &ability);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_TARGET_ONLY_SPEC_H
