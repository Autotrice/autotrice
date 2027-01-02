// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DESTROY_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DESTROY_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Destroy` / `DestroyAll` link read by `destroy_handler.cpp`.
struct DestroySpec
{
    bool forgetOtherTargets = false;
    bool hasMaxTotalTargetCMC = false;
    QString maxTotalTargetCMCRaw;
    QString noRegenValid;
    bool rememberAllObjects = false;
    bool rememberDestroyed = false;
    bool rememberLKI = false;
    bool rememberTargets = false;
    QString validCardsRaw;

    static DestroySpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        DestroySpec spec;
        spec.forgetOtherTargets = saysTrue(ability.param(QStringLiteral("ForgetOtherTargets")));
        spec.hasMaxTotalTargetCMC = ability.has(QStringLiteral("MaxTotalTargetCMC"));
        spec.maxTotalTargetCMCRaw = ability.param(QStringLiteral("MaxTotalTargetCMC"));
        spec.noRegenValid = ability.param(QStringLiteral("NoRegenValid")).trimmed();
        spec.rememberAllObjects = saysTrue(ability.param(QStringLiteral("RememberAllObjects")));
        spec.rememberDestroyed = saysTrue(ability.param(QStringLiteral("RememberDestroyed")));
        spec.rememberLKI = saysTrue(ability.param(QStringLiteral("RememberLKI")));
        spec.rememberTargets = saysTrue(ability.param(QStringLiteral("RememberTargets")));
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        return spec;
    }

    static std::shared_ptr<const DestroySpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DestroySpec>(ability, &DestroySpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DESTROY_SPEC_H
