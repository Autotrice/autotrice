// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PLAY_PERMISSIONS_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PLAY_PERMISSIONS_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a static line read by `server_play_permissions.cpp`.
struct PlayPermissionsSpec
{
    bool hasAddKeyword = false;
    QString affectedRaw;
    QString descriptionRaw;
    bool hasEffectZone = false;
    bool hasMayPlay = false;
    bool hasMayPlayPlayer = false;
    bool hasMayPlayWithFlash = false;

    static PlayPermissionsSpec parse(const ScriptAbility &ability)
    {
        PlayPermissionsSpec spec;
        spec.hasAddKeyword = ability.has(QStringLiteral("AddKeyword"));
        spec.affectedRaw = ability.param(QStringLiteral("Affected"));
        spec.descriptionRaw = ability.param(QStringLiteral("Description"));
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.hasMayPlay = ability.has(QStringLiteral("MayPlay"));
        spec.hasMayPlayPlayer = ability.has(QStringLiteral("MayPlayPlayer"));
        spec.hasMayPlayWithFlash = ability.has(QStringLiteral("MayPlayWithFlash"));
        return spec;
    }

    static std::shared_ptr<const PlayPermissionsSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PlayPermissionsSpec>(ability, &PlayPermissionsSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PLAY_PERMISSIONS_SPEC_H
