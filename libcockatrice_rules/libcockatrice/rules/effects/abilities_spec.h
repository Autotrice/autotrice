// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ABILITIES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ABILITIES_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the activated-ability keys read by `server_abilities.cpp` and `server_mana.cpp`.
struct AbilitiesSpec
{
    bool hasActivationGameTypes = false;
    QString activationZoneRaw;
    QString activationZone;
    QString additionalActivationZone;
    QString costRaw;
    bool crewPowerOk = false;
    int crewPower = 0;
    QString spellDescription;

    static AbilitiesSpec parse(const ScriptAbility &ability)
    {
        AbilitiesSpec spec;
        spec.hasActivationGameTypes = ability.has(QStringLiteral("ActivationGameTypes"));
        spec.activationZoneRaw = ability.param(QStringLiteral("ActivationZone"));
        spec.activationZone = spec.activationZoneRaw.trimmed();
        spec.additionalActivationZone = ability.param(QStringLiteral("AdditionalActivationZone")).trimmed();
        spec.costRaw = ability.param(QStringLiteral("Cost"));
        spec.crewPower = ability.param(QStringLiteral("CrewPower")).trimmed().toInt(&spec.crewPowerOk);
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        return spec;
    }

    static std::shared_ptr<const AbilitiesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<AbilitiesSpec>(ability, &AbilitiesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ABILITIES_SPEC_H
