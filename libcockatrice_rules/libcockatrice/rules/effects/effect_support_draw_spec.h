// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DRAW_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DRAW_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the draw replacement keys read by `effect_support_draw.cpp`.
struct EffectSupportDrawSpec
{
    bool hasActivePhases = false;
    QString activePhasesRaw;
    bool hasActiveZones = false;
    QString activeZones;
    bool hellbent = false;
    QString isPresent;
    QString number;
    bool playerTurn = false;
    QString presentCompare;
    QString presentZone;
    bool hasValidCause = false;
    QString validCause;
    QString validPlayer;

    static EffectSupportDrawSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        EffectSupportDrawSpec spec;
        spec.hasActivePhases = ability.has(QStringLiteral("ActivePhases"));
        spec.activePhasesRaw = ability.param(QStringLiteral("ActivePhases"));
        spec.hasActiveZones = ability.has(QStringLiteral("ActiveZones"));
        spec.activeZones = ability.param(QStringLiteral("ActiveZones")).trimmed();
        spec.hellbent = saysTrue(ability.param(QStringLiteral("Hellbent")));
        spec.isPresent = ability.param(QStringLiteral("IsPresent")).trimmed();
        spec.number = ability.param(QStringLiteral("Number")).trimmed();
        spec.playerTurn = saysTrue(ability.param(QStringLiteral("PlayerTurn")));
        spec.presentCompare = ability.param(QStringLiteral("PresentCompare")).trimmed();
        spec.presentZone = ability.param(QStringLiteral("PresentZone")).trimmed();
        spec.hasValidCause = ability.has(QStringLiteral("ValidCause"));
        spec.validCause = ability.param(QStringLiteral("ValidCause")).trimmed();
        spec.validPlayer = ability.param(QStringLiteral("ValidPlayer")).trimmed();
        return spec;
    }

    static std::shared_ptr<const EffectSupportDrawSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EffectSupportDrawSpec>(ability, &EffectSupportDrawSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EFFECT_SUPPORT_DRAW_SPEC_H
