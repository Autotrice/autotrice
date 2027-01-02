// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_RULES_CAPABILITIES_SPEC_H
#define COCKATRICE_RULES_EFFECTS_RULES_CAPABILITIES_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed script-line metadata read by `server_rules_capabilities.cpp`.
struct RulesCapabilitiesSpec
{
    QString activationZone;
    QString cost;
    QString costDesc;
    QString description;
    QString spellDescription;
    QString stackDescription;
    bool hasTokenScript = false;
    QStringList tokenScripts;
    QString validSA;

    static RulesCapabilitiesSpec parse(const ScriptAbility &ability)
    {
        RulesCapabilitiesSpec spec;
        spec.activationZone = ability.param(QStringLiteral("ActivationZone")).trimmed();
        spec.cost = ability.param(QStringLiteral("Cost")).trimmed();
        spec.costDesc = ability.param(QStringLiteral("CostDesc")).trimmed();
        spec.description = ability.param(QStringLiteral("Description")).trimmed();
        spec.spellDescription = ability.param(QStringLiteral("SpellDescription")).trimmed();
        spec.stackDescription = ability.param(QStringLiteral("StackDescription")).trimmed();
        spec.hasTokenScript = ability.has(QStringLiteral("TokenScript"));
        if (spec.hasTokenScript) {
            spec.tokenScripts =
                splitTrimmed(ability.param(QStringLiteral("TokenScript")), QLatin1Char(','), Qt::KeepEmptyParts);
        }
        spec.validSA = ability.param(QStringLiteral("ValidSA")).trimmed();
        return spec;
    }

    static std::shared_ptr<const RulesCapabilitiesSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<RulesCapabilitiesSpec>(ability, &RulesCapabilitiesSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_RULES_CAPABILITIES_SPEC_H
